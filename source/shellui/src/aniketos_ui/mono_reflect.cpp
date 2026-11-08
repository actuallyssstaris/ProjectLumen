#include "aniketos_ui/mono_reflect.hpp"

#include "aniketos_ui/diag_lookup.hpp"
#include "aniketos_ui/mono_property_cache.hpp"

#include <cstring>

namespace AniketosUI::Reflect {

namespace Diag = X5Guard::Diag;
namespace Lookup = AniketosUI::DiagLookup;

/* Method and accessor lookups are noted in MonoPropertyCache (once per
   target, after a resolve); the helpers below note theirs the same way:
   First() keeps a repeated per-frame call to a hash, `what` is built once. */

namespace {
bool type_is(MonoType *type, const char *expected) {
  char *name = type ? mono_type_get_name(type) : nullptr;
  const bool same = name && expected && std::strcmp(name, expected) == 0;
  if (name && mono_free)
    mono_free(name);
  return same;
}
} // namespace

bool HasSignature(MonoMethod *method, std::initializer_list<const char *> params,
                  const char *returns) {
  MonoMethodSignature *signature =
      method && mono_method_signature && mono_signature_get_param_count &&
              mono_signature_get_params && mono_type_get_name
          ? mono_method_signature(method)
          : nullptr;
  if (!signature || mono_signature_get_param_count(signature) != params.size())
    return false;
  if (returns && (!mono_signature_get_return_type ||
                  !type_is(mono_signature_get_return_type(signature), returns)))
    return false;
  void *iter = nullptr;
  for (const char *expected : params)
    if (!type_is(mono_signature_get_params(signature, &iter), expected))
      return false;
  return true;
}

MonoMethod *MethodOf(MonoClass *klass, const char *name, int parameters) {
  /* Kept per class: the runtime compares the name with every method of every
     class up the chain, and per-frame code asks the same questions again. */
  return MonoPropertyCache::Method(klass, name, parameters);
}

MonoMethod *MethodOf(MonoObject *object, const char *name, int parameters) {
  if (!object) {
    Lookup::NullTarget(Diag::Kind::Method, name, parameters);
    return nullptr;
  }
  return MethodOf(mono_object_get_class(object), name, parameters);
}

MonoClassField *FindField(MonoObject *object, const char *name) {
  if (!object) {
    Lookup::NullTarget(Diag::Kind::Field, name, -1);
    return nullptr;
  }
  MonoClass *own = mono_object_get_class(object);
  for (MonoClass *klass = own; klass; klass = mono_class_get_parent(klass))
    if (MonoClassField *field = mono_class_get_field_from_name(klass, name))
      return field;
  /* No hit note: a field read per frame would hash its name every call. */
  if (Lookup::First(own, name, -1, Lookup::kMiss))
    Diag::Note(Diag::Kind::Field,
               Lookup::What(Lookup::ClassName(own), name, -1).c_str(), false,
               "no field of that name on the class or a parent");
  return nullptr;
}

MonoObject *FieldValue(MonoObject *object, const char *name) {
  static MonoObject *(*value_object)(MonoDomain *, MonoClassField *,
                                     MonoObject *) = nullptr;
  if (!value_object)
    value_object = reinterpret_cast<decltype(value_object)>(
        libmono_symbol("mono_field_get_value_object"));
  if (!value_object) {
    if (Lookup::First(nullptr, "mono_field_get_value_object", 0, Lookup::kMiss))
      Diag::Note(Diag::Kind::Symbol, "libmono:mono_field_get_value_object",
                 false, "not exported");
    return nullptr;
  }
  /* A missing field is noted by FindField; a null value is not a miss. */
  MonoClassField *field = FindField(object, name);
  return field ? value_object(mono_domain_get(), field, object) : nullptr;
}

MonoClass *NestedClass(MonoClass *outer, const char *name) {
  static MonoClass *(*nested_types)(MonoClass *, void **) = nullptr;
  if (!nested_types)
    nested_types = reinterpret_cast<decltype(nested_types)>(
        libmono_symbol("mono_class_get_nested_types"));
  if (!outer) {
    Lookup::NullTarget(Diag::Kind::Class, name, -1);
    return nullptr;
  }
  void *iter = nullptr;
  if (nested_types)
    while (MonoClass *inner = nested_types(outer, &iter))
      if (!std::strcmp(mono_class_get_name(inner), name))
        return inner;
  if (Lookup::First(outer, name, -1, Lookup::kMiss))
    Diag::Note(Diag::Kind::Class,
               (Lookup::ClassName(outer) + "+" + name).c_str(), false,
               nested_types ? "no nested class of that name"
                            : "mono_class_get_nested_types not exported");
  return nullptr;
}

bool EnumValue(MonoClass *type, const char *member, int32_t *value) {
  if (!type) {
    Lookup::NullTarget(Diag::Kind::Enum, member, -1);
    return false;
  }
  MonoClassField *field = mono_class_get_field_from_name(type, member);
  if (!field) {
    if (Lookup::First(type, member, -1, Lookup::kMiss))
      Diag::Note(Diag::Kind::Enum,
                 Lookup::What(Lookup::ClassName(type), member, -1).c_str(),
                 false, "no member of that name");
    return false;
  }
  mono_field_static_get_value(mono_class_vtable(mono_domain_get(), type), field,
                              value);
  return true;
}

MonoImage *LoadedImage(const char *name) {
  static MonoImage *(*image_loaded)(const char *) = nullptr;
  if (!image_loaded)
    image_loaded = reinterpret_cast<decltype(image_loaded)>(
        libmono_symbol("mono_image_loaded"));
  MonoImage *image = image_loaded ? image_loaded(name) : nullptr;
  /* Not noted per miss: callers poll this until the system loads the image
     late, so a miss is not yet a failure. The first hit is noted. */
  if (image && Lookup::First(nullptr, name, 0, Lookup::kHit))
    Diag::Note(Diag::Kind::Image, name, true);
  return image;
}

bool Call(MonoObject *object, const char *name, int parameters,
          void **arguments, MonoObject **result) {
  MonoMethod *method = MethodOf(object, name, parameters);
  if (!method)
    return false;
  MonoObject *exception = nullptr;
  MonoObject *value = mono_runtime_invoke(method, object, arguments, &exception);
  if (result)
    *result = value;
  return !exception;
}

bool FloatProperty(MonoObject *object, const char *getter, float *out) {
  /* Direct first: a float getter cannot throw. Invoke if it has no entry. */
  if (object && Read(object, getter, out))
    return true;
  MonoObject *value = nullptr;
  if (!Call(object, getter, 0, nullptr, &value) || !value)
    return false;
  *out = *static_cast<float *>(mono_object_unbox(value));
  return true;
}

void *Compiled(MonoMethod *method) {
  return method ? MonoPropertyCache::CompiledMethod(method) : nullptr;
}

void *Thunk(MonoClass *klass, const char *name, int parameters) {
  return Compiled(MethodOf(klass, name, parameters));
}

void *Thunk(MonoObject *object, const char *name, int parameters) {
  if (!object) {
    Lookup::NullTarget(Diag::Kind::Method, name, parameters);
    return nullptr;
  }
  return Thunk(mono_object_get_class(object), name, parameters);
}

float FloatProperty(MonoObject *object, const char *getter) {
  float value = 0.0f;
  FloatProperty(object, getter, &value);
  return value;
}

} // namespace AniketosUI::Reflect
