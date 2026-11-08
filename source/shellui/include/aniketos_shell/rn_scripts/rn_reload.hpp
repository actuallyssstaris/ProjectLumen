#pragma once

#include <atomic>
#include <cstdint>

/* How long Home or Control Center must have been up before we reload it. */
constexpr int64_t kRnAppSettleMs = 4000;

/* True while an app is still settling at now_ms: it started at started_ms,
 * or, when its start was not seen (0: we came into a ShellUI whose app was
 * already starting), at hooks_ms, when our hooks went live. Both 0: never
 * held. Reloading an app a second into its start hung ShellUI. */
inline bool rn_app_settling(int64_t now_ms, int64_t started_ms,
                            int64_t hooks_ms, int64_t settle_ms) {
  const int64_t since = started_ms != 0 ? started_ms : hooks_ms;
  return since != 0 && now_ms - since < settle_ms;
}

/* The same reload delay_ms after the last request, so a slider stepped
 * repeatedly reloads Home once it rests. */
void shellui_request_home_reload_after(int delay_ms);
/* Home's bundle is starting (script_injector): a reload asked for in the next
 * few seconds waits until Home is up. */
void shellui_note_home_start(void);
/* The same for Control Center (NPXS40003). */
void shellui_note_control_center_start(void);
/* The same for the notification overlay (NPXS40011). */
void shellui_note_overlay_start(void);
/* Our hooks went live (prx.cpp): the start of an app whose start we did not
 * see. */
void shellui_note_hooks_published(void);
/* Turns a due delayed reload into `pending`. True when nothing can be applied
 * yet: none is pending, or Home is starting, and then `pending` stays set. */
bool shellui_home_reload_held(std::atomic<bool> &pending);
/* The presence dot (script_injector) is read by Home and Control Center when
 * they start: reload Control Center, and Home with it if asked, delay_ms
 * after the last request, so stepping through the choices reloads once, and
 * never before Control Center has been up kRnAppSettleMs. */
void shellui_request_presence_reload(int delay_ms, bool home_too);
/* Reload the notification overlay delay_ms after the last request, never
 * before it has been up kRnAppSettleMs nor on the tick of the Control
 * Center's reload. Applied by shellui_poll_presence_reload. */
void shellui_request_overlay_reload(int delay_ms);
/** UI thread only. */
void shellui_poll_presence_reload(void);
