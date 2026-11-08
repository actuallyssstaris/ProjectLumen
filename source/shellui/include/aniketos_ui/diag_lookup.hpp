/* x5Guard notes for the managed lookup chokepoints (Get_Address_of_Method,
 * getDLLimage, Reflect, MonoPropertyCache).
 *
 * Hot-path rule: some of these lookups run per frame with the same arguments.
 * Nothing is formatted on a repeated hit or a repeated miss: First() is a
 * hash and a probe of a fixed table, and only the first hit and the first
 * miss of each target build their `what` and reach Diag::Note. So the report
 * counts distinct targets that resolved or missed, not calls. */
#pragma once

#include "external_symbols.hpp"
#include "x5guard/diag.hpp"

#include <atomic>
#include <initializer_list>
#include <cstdint>
#include <cstring>
#include <string>

namespace AniketosUI::DiagLookup {

enum Tag : unsigned { kHit = 1, kMiss = 2, kNull = 3 };

/* True only the first time (owner, name, n, tag, name2) is seen. Names are
 * hashed by content, so a std::string's c_str() works as well as a literal. When the
 * table is full it answers false: the notes stop, the caller never blocks. */
inline bool First(const void *owner, const char *name, int n, Tag tag,
                  const char *name2 = nullptr) {
  constexpr size_t kSlots = 4096; /* power of two */
  static std::atomic<uint64_t> seen[kSlots];
  uint64_t h = 1469598103934665603ull ^ reinterpret_cast<uintptr_t>(owner);
  h *= 1099511628211ull;
  h ^= (static_cast<uint64_t>(static_cast<uint32_t>(n)) << 8) | tag;
  h *= 1099511628211ull;
  for (const char *text : {name, name2})
    for (const char *p = text; p && *p; ++p) {
      h ^= static_cast<unsigned char>(*p);
      h *= 1099511628211ull;
    }
  h |= 1; /* 0 marks an empty slot */
  const size_t start = static_cast<size_t>(h ^ (h >> 29));
  for (size_t probe = 0; probe < 16; ++probe) {
    std::atomic<uint64_t> &slot = seen[(start + probe) & (kSlots - 1)];
    uint64_t current = slot.load(std::memory_order_relaxed);
    if (current == 0 &&
        slot.compare_exchange_strong(current, h, std::memory_order_relaxed))
      return true;
    if (current == h)
      return false;
  }
  return false;
}

/* "Namespace.Class" (or "Class"), "?" when unknown. Miss/first-hit path only. */
inline std::string ClassName(MonoClass *klass) {
  if (!klass || !mono_class_get_name)
    return "?";
  const char *name = mono_class_get_name(klass);
  const char *space =
      mono_class_get_namespace ? mono_class_get_namespace(klass) : nullptr;
  std::string out = space && *space ? std::string(space) + "." : std::string();
  return out + (name ? name : "?");
}

inline std::string ImageName(MonoImage *image) {
  static const char *(*image_name)(MonoImage *) = nullptr;
  if (!image_name)
    image_name = reinterpret_cast<decltype(image_name)>(
        libmono_symbol("mono_image_get_name"));
  const char *name = image && image_name ? image_name(image) : nullptr;
  return name ? name : "?";
}

/* The arities `name` has on `klass` (and its parents when asked): "0, 2", or
 * empty. Walks the method list once; called on a first miss only. */
inline std::string ArgcsOf(MonoClass *klass, const char *name, bool parents) {
  std::string out;
  if (!name || !mono_class_get_methods || !mono_method_get_name ||
      !mono_method_signature || !mono_signature_get_param_count)
    return out;
  for (; klass; klass = parents && mono_class_get_parent
                            ? mono_class_get_parent(klass)
                            : nullptr) {
    void *iter = nullptr;
    while (MonoMethod *method = mono_class_get_methods(klass, &iter)) {
      const char *method_name = mono_method_get_name(method);
      MonoMethodSignature *sig = mono_method_signature(method);
      if (!method_name || !sig || std::strcmp(method_name, name) != 0)
        continue;
      if (!out.empty())
        out += ", ";
      out += std::to_string(mono_signature_get_param_count(sig));
    }
  }
  return out;
}

/* "Class.name/argc"; argc < 0 leaves the "/argc" out. */
inline std::string What(const std::string &klass, const char *name, int argc) {
  std::string out = klass + "." + (name ? name : "?");
  return argc < 0 ? out : out + "/" + std::to_string(argc);
}

/* A lookup handed a null class or object: an earlier lookup of the caller
 * missed, and that miss is the one noted. Nothing more is noted here (a
 * report full of "null target" hides the real miss). */
inline void NullTarget(X5Guard::Diag::Kind, const char *, int) {}

} // namespace AniketosUI::DiagLookup
