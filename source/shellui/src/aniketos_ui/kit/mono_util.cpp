/* Kabuki kit Mono helpers. Adapted from Kabuki
 * (https://github.com/stupiditytries/kabuki-ps5, src/shellui/native-worker.inc),
 * Copyright (C) stupiditytries, GPL-3.0-or-later. */
#include "aniketos_ui/kit/mono_util.hpp"

#include <onion/log.h>

#include <cstring>

namespace AniketosUI::Kit {

MonoMethod *Exact(MonoClass *klass, const char *name,
                  std::initializer_list<const char *> parameters) {
  if (!klass || !name || !mono_class_get_methods || !mono_method_get_name ||
      !mono_method_signature || !mono_signature_get_param_count ||
      !mono_signature_get_params || !mono_type_get_name || !mono_class_get_parent)
    return nullptr;
  for (MonoClass *c = klass; c; c = mono_class_get_parent(c)) {
    void *iter = nullptr;
    while (MonoMethod *m = mono_class_get_methods(c, &iter)) {
      if (std::strcmp(mono_method_get_name(m), name) != 0)
        continue;
      MonoMethodSignature *sig = mono_method_signature(m);
      if (!sig || mono_signature_get_param_count(sig) != parameters.size())
        continue;
      void *pi = nullptr;
      bool match = true;
      for (const char *expected : parameters) {
        MonoType *type = mono_signature_get_params(sig, &pi);
        if (!expected)
          continue;
        char *actual = type ? mono_type_get_name(type) : nullptr;
        match = match && actual && std::strcmp(actual, expected) == 0;
        if (actual && mono_free)
          mono_free(actual);
      }
      if (match)
        return m;
    }
  }
  LOG_WARN("[KIT] missing %s.%s/%d", mono_class_get_name(klass), name,
           int(parameters.size()));
  return nullptr;
}

bool Try(MonoMethod *method, void *object, void **args, MonoObject **out) {
  if (!method || !mono_runtime_invoke)
    return false;
  MonoObject *exception = nullptr;
  MonoObject *value = mono_runtime_invoke(method, object, args, &exception);
  if (exception) {
    LOG_WARN("[KIT] %s threw", mono_method_get_name(method));
    return false;
  }
  if (out)
    *out = value;
  return true;
}

ManagedText::ManagedText(const char *text) {
  if (!mono_string_new || !mono_gchandle_new)
    return;
  MonoDomain *domain = mono_domain_get ? mono_domain_get() : nullptr;
  if (!domain)
    domain = Root_Domain;
  MonoString *value = domain && text ? mono_string_new(domain, text) : nullptr;
  if (value)
    pin_ = mono_gchandle_new(reinterpret_cast<MonoObject *>(value), 1);
}

ManagedText::~ManagedText() {
  if (pin_ && mono_gchandle_free)
    mono_gchandle_free(pin_);
}

MonoObject *ManagedText::Get() const {
  return pin_ && mono_gchandle_get_target ? mono_gchandle_get_target(pin_) : nullptr;
}

} // namespace AniketosUI::Kit
