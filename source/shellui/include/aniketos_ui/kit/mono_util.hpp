/* Kabuki kit, console side only: the few guarded Mono calls the kit makes.
 * Internal to the kit (layouts never include this). UI thread.
 *
 * Adapted from Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/shellui/native-worker.inc), Copyright (C) stupiditytries,
 * GPL-3.0-or-later.
 */
#pragma once

#include "aniketos_ui/mono_symbols.hpp"
#include "external_symbols.hpp"

#include <cstdint>
#include <initializer_list>

namespace AniketosUI::Kit {

/* `name` on `klass` or a parent with exactly these parameter types (full
   names as mono_type_get_name writes them; nullptr matches any type). */
MonoMethod *Exact(MonoClass *klass, const char *name,
                  std::initializer_list<const char *> parameters);
/* Invokes `method`; false when it is missing or threw (never crashes on a
   managed exception). */
bool Try(MonoMethod *method, void *object, void **args,
         MonoObject **out = nullptr);
/* A managed string pinned for the scope. */
class ManagedText {
public:
  explicit ManagedText(const char *text);
  ~ManagedText();
  ManagedText(const ManagedText &) = delete;
  ManagedText &operator=(const ManagedText &) = delete;
  MonoObject *Get() const;

private:
  uint32_t pin_ = 0;
};

} // namespace AniketosUI::Kit
