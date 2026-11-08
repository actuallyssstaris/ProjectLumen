#include "aniketos_ui/mono_property_cache.hpp"

#include "aniketos_ui/diag_lookup.hpp"
#include "hooked_funcs.hpp"

#include <atomic>
#include <cstring>

namespace AniketosUI::MonoPropertyCache {
namespace {

/* power of two; a few hundred entries are used (accessors and methods) */
constexpr size_t kSlots = 2048;
constexpr size_t kNameCapacity = 40;
/* Kinds from here up are methods, by arity; below are the accessor Kinds. */
constexpr int kMethodKind = 8;
/* The key is the MonoMethod itself (in the klass slot) with an empty name. */
constexpr int kCompiledKind = 3;

struct Slot {
  MonoClass *klass;
  int kind;
  char name[kNameCapacity];
  void *value;
};

Slot s_slots[kSlots];
std::atomic_flag s_lock = ATOMIC_FLAG_INIT;

struct Guard {
  Guard() {
    while (s_lock.test_and_set(std::memory_order_acquire)) {
    }
  }
  ~Guard() { s_lock.clear(std::memory_order_release); }
};

bool matches(const Slot &slot, MonoClass *klass, int kind, const char *name) {
  return slot.klass == klass && slot.kind == kind &&
         std::strcmp(slot.name, name) == 0;
}

size_t hash_key(MonoClass *klass, const char *name, int kind) {
  uint64_t hash = 1469598103934665603ull ^ reinterpret_cast<uintptr_t>(klass);
  hash *= 1099511628211ull;
  hash ^= static_cast<uint64_t>(kind);
  hash *= 1099511628211ull;
  for (const char *p = name; *p; ++p) {
    hash ^= static_cast<unsigned char>(*p);
    hash *= 1099511628211ull;
  }
  return static_cast<size_t>(hash ^ (hash >> 29));
}

void *resolve_accessor(MonoClass *klass, const char *property, int kind_id) {
  const Kind kind = static_cast<Kind>(kind_id);
  MonoProperty *prop = mono_class_get_property_from_name(klass, property);
  if (!prop)
    return nullptr;
  MonoMethod *method = kind == Kind::GetThunk
                           ? mono_property_get_get_method(prop)
                           : mono_property_get_set_method(prop);
  if (!method)
    return nullptr;
  if (kind == Kind::SetMethod)
    return method;
  return reinterpret_cast<void *>(mono_compile_method(method));
}

/* The first class up from `klass` that has the method. */
void *resolve_method(MonoClass *klass, const char *name, int kind_id) {
  for (; klass; klass = mono_class_get_parent(klass))
    if (MonoMethod *method = mono_class_get_method_from_name(
            klass, name, kind_id - kMethodKind))
      return method;
  return nullptr;
}

void *resolve_compiled(MonoClass *method, const char *, int) {
  return mono_compile_method
             ? reinterpret_cast<void *>(
                   mono_compile_method(reinterpret_cast<MonoMethod *>(method)))
             : nullptr;
}

/* x5Guard: called after a resolve (never on a cache hit), so per-frame
   callers pay nothing here once the answer is cached; a failure is not
   cached, and DiagLookup::First keeps a repeated one to a hash and a probe. */
void *note(MonoClass *klass, const char *name, int kind_id, void *value) {
  namespace Diag = X5Guard::Diag;
  namespace Lookup = AniketosUI::DiagLookup;
  if (!Lookup::First(klass, name, kind_id, value ? Lookup::kHit : Lookup::kMiss))
    return value;
  if (kind_id == kCompiledKind) {
    MonoMethod *method = reinterpret_cast<MonoMethod *>(klass);
    const char *method_name =
        mono_method_get_name ? mono_method_get_name(method) : nullptr;
    Diag::Note(Diag::Kind::Method,
               ("compile " + std::string(method_name ? method_name : "?")).c_str(),
               value != nullptr, value ? "" : "mono_compile_method returned 0");
    return value;
  }
  const std::string klass_name = Lookup::ClassName(klass);
  if (kind_id >= kMethodKind) {
    const int argc = kind_id - kMethodKind;
    std::string detail;
    if (!value) {
      const std::string argcs = Lookup::ArgcsOf(klass, name, true);
      detail = argcs.empty() ? "no method of that name on the class or a parent"
                             : "method has argc " + argcs + " only";
    }
    Diag::Note(Diag::Kind::Method, Lookup::What(klass_name, name, argc).c_str(),
               value != nullptr, detail);
    return value;
  }
  const bool getter = static_cast<Kind>(kind_id) == Kind::GetThunk;
  std::string detail;
  if (!value)
    detail = mono_class_get_property_from_name(klass, name)
                 ? (getter ? "property found, no getter" : "property found, no setter")
                 : "no property of that name";
  Diag::Note(Diag::Kind::Field,
             (Lookup::What(klass_name, name, -1) + (getter ? ":get" : ":set")).c_str(),
             value != nullptr, detail);
  return value;
}

void *cached(MonoClass *klass, const char *property, int kind_id,
             void *(*resolve)(MonoClass *, const char *, int)) {
  if (!property)
    return nullptr;
  if (!klass) {
    AniketosUI::DiagLookup::NullTarget(
        kind_id >= kMethodKind ? X5Guard::Diag::Kind::Method
                               : X5Guard::Diag::Kind::Field,
        property, kind_id >= kMethodKind ? kind_id - kMethodKind : -1);
    return nullptr;
  }
  const size_t length = std::strlen(property);
  if (length >= kNameCapacity)
    return note(klass, property, kind_id, resolve(klass, property, kind_id));

  size_t index = hash_key(klass, property, kind_id) & (kSlots - 1);
  {
    Guard guard;
    for (size_t probe = 0; probe < 16; ++probe) {
      const Slot &slot = s_slots[(index + probe) & (kSlots - 1)];
      if (!slot.klass)
        break;
      if (matches(slot, klass, kind_id, property))
        return slot.value;
    }
  }

  /* Resolve outside the lock: the runtime takes its own locks, and a second
     thread resolving the same key simply stores the same answer. Failures
     are not cached, so a property that appears later is still found. */
  void *value = note(klass, property, kind_id, resolve(klass, property, kind_id));
  if (!value)
    return nullptr;

  Guard guard;
  for (size_t probe = 0; probe < 16; ++probe) {
    Slot &slot = s_slots[(index + probe) & (kSlots - 1)];
    if (matches(slot, klass, kind_id, property))
      return slot.value;
    if (!slot.klass) {
      std::memcpy(slot.name, property, length + 1);
      slot.kind = kind_id;
      slot.value = value;
      slot.klass = klass;
      break;
    }
  }
  return value;
}

} // namespace

void *Accessor(MonoClass *klass, const char *property, Kind kind) {
  return cached(klass, property, static_cast<int>(kind), resolve_accessor);
}

MonoMethod *Method(MonoClass *klass, const char *name, int parameters) {
  return static_cast<MonoMethod *>(
      cached(klass, name, kMethodKind + parameters, resolve_method));
}

void *CompiledMethod(MonoMethod *method) {
  return cached(reinterpret_cast<MonoClass *>(method), "", kCompiledKind,
                resolve_compiled);
}

MonoObject *ScratchColor(float r, float g, float b, float a) {
  static void (*constructor)(MonoObject *, float, float, float, float) =
      nullptr;
  static MonoObject *payload = nullptr;
  static bool failed = false;

  if (!payload && !failed) {
    MonoClass *color_class =
        pui_img ? mono_class_from_name(pui_img, "Sce.PlayStation.PUI", "UIColor")
                : nullptr;
    MonoObject *boxed = CreateUIColorBoxed(0.0f, 0.0f, 0.0f, 0.0f);
    const uint64_t address =
        color_class ? Get_Address_of_Method(pui_img, color_class, ".ctor", 4)
                    : 0;
    /* Pinned for the life of the process: `payload` points into the box. */
    if (boxed && address && mono_gchandle_new &&
        mono_gchandle_new(boxed, /*pinned=*/1)) {
      constructor = decltype(constructor)(address);
      payload = static_cast<MonoObject *>(mono_object_unbox(boxed));
    }
    failed = payload == nullptr;
  }
  if (!payload)
    return CreateUIColor(r, g, b, a);
  constructor(payload, r, g, b, a);
  return payload;
}

} // namespace AniketosUI::MonoPropertyCache
