#pragma once

/* util end of the remote bridge to ShellUI (include/remote_protocol.hpp). */

#include <string>

namespace web {

/* Runs `op` in ShellUI and waits at most timeout_ms. True: result_json is the
   op's JSON. False: result_json is an error code: "shellui_unavailable" (not
   attached), "shellui_timeout", "shellui_busy" (too many calls in flight),
   "bad_request" (op or args_json invalid), or the op's own code ("not_found",
   "console_only", "approval_busy", ...). Any thread; blocks the caller. */
bool bridge_call(const char *op, const std::string &args_json,
                 std::string &result_json, int timeout_ms);

bool bridge_connected();

/* BREW_UTIL_REMOTE_ATTACH: serves ShellUI on this IPC connection until it
   ends, then shuts it down (the IPC client thread closes it). */
void bridge_serve(int fd);

} // namespace web
