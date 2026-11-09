#pragma once

/* Ops the web remote (util's connect API) can call in ShellUI, and events
 * ShellUI pushes to it. The bridge itself: shellui/src/remote/. */

#include <string>

/* result: the op's JSON on success. On failure error_code is a plain name
   ([a-z0-9._], e.g. "not_found", "console_only"); "retry" re-runs a UI-thread
   op on a later frame until the caller's deadline. */
using RemoteFn = bool (*)(const std::string &args, std::string &result,
                          std::string &error_code);

/* op must outlive the module (a string literal) and be a plain name. ui_thread
   ops run in RemoteBridge::Tick, one per frame (Mono, g_settings, dialogs);
   the others on the bridge's reader thread (no Mono there). Any thread; a
   second registration of the same op replaces the first. */
void remote_register(const char *op, RemoteFn fn, bool ui_thread);

/* Any thread; dropped while util is not attached. "changed" is coalesced:
   only the latest one waiting is sent. */
void remote_emit(const char *event, const std::string &json);
