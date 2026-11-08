#include "aniketos_shell/rn_scripts/rn_reload.hpp"

#include "aniketos_ui/monotonic_clock.hpp"
#include "hooked_funcs.hpp"

#include <onion/log.h>

/* Signed: a start noted on another thread can be later than this reading. */
static int64_t now_ms() {
  return static_cast<int64_t>(AniketosUI::MonotonicMs());
}

/* When a delayed Home reload is due; 0 when none is. */
static std::atomic<int64_t> s_home_reload_due_ms{0};

void shellui_request_home_reload_after(int delay_ms) {
  s_home_reload_due_ms.store(now_ms() + delay_ms, std::memory_order_release);
}

/* When Home's bundle last started to run; 0 when not seen. A reload asked
   for while Home is still starting waits until it has been up
   kRnAppSettleMs: three switches flipped in a row once reloaded Home a
   second into its start, and ShellUI hung (2026-10-17, slim 11.40). When we
   come into a ShellUI that is still starting, Home's bundle already runs and
   its start is never seen: then the moment our hooks went live counts. */
static std::atomic<int64_t> s_home_started_ms{0};
static std::atomic<int64_t> s_control_center_started_ms{0};
static std::atomic<int64_t> s_overlay_started_ms{0};
static std::atomic<int64_t> s_hooks_published_ms{0};

void shellui_note_home_start(void) {
  s_home_started_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_control_center_start(void) {
  s_control_center_started_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_overlay_start(void) {
  s_overlay_started_ms.store(now_ms(), std::memory_order_release);
}

void shellui_note_hooks_published(void) {
  s_hooks_published_ms.store(now_ms(), std::memory_order_release);
}

static bool settling(const std::atomic<int64_t> &started) {
  return rn_app_settling(now_ms(), started.load(std::memory_order_acquire),
                         s_hooks_published_ms.load(std::memory_order_acquire),
                         kRnAppSettleMs);
}

bool shellui_home_reload_held(std::atomic<bool> &pending) {
  int64_t due = s_home_reload_due_ms.load(std::memory_order_acquire);
  if (due != 0 && now_ms() >= due &&
      s_home_reload_due_ms.compare_exchange_strong(due, 0,
                                                   std::memory_order_acq_rel))
    pending.store(true, std::memory_order_release);
  if (!pending.load(std::memory_order_acquire))
    return true;
  return settling(s_home_started_ms);
}

/* When the presence-dot reload is due; 0 when none is. */
static std::atomic<int64_t> s_presence_reload_due_ms{0};

static std::atomic<bool> s_presence_reload_home_too{false};

void shellui_request_presence_reload(int delay_ms, bool home_too) {
  if (home_too)
    s_presence_reload_home_too.store(true, std::memory_order_release);
  s_presence_reload_due_ms.store(now_ms() + delay_ms,
                                 std::memory_order_release);
}

/* When the notification overlay reload is due; 0 when none is. */
static std::atomic<int64_t> s_overlay_reload_due_ms{0};

void shellui_request_overlay_reload(int delay_ms) {
  s_overlay_reload_due_ms.store(now_ms() + delay_ms, std::memory_order_release);
}

/* True when it reloaded Control Center on this tick. */
static bool poll_control_center_reload(void) {
  const int64_t due = s_presence_reload_due_ms.load(std::memory_order_acquire);
  if (due == 0 || now_ms() < due)
    return false;
  /* kept due: tried again each tick until Control Center has settled */
  if (settling(s_control_center_started_ms))
    return false;
  s_presence_reload_due_ms.store(0, std::memory_order_release);
  const bool home =
      s_presence_reload_home_too.exchange(false, std::memory_order_acq_rel);
  LOG_INFO("applying NPXS40003 Control Center reload%s (presence dot, clock)",
           home ? ", Home queued too" : "");
  /* Home through its own queue: one reload however many asked, never into a
     Home still starting, and not on the same tick as the Control Center. */
  if (home)
    shellui_request_home_reload();
  ReloadRNPSApp("NPXS40003");
  return true;
}

void shellui_poll_presence_reload(void) {
  if (poll_control_center_reload())
    return;
  const int64_t due = s_overlay_reload_due_ms.load(std::memory_order_acquire);
  /* kept due while the overlay settles, like the Control Center above */
  if (due == 0 || now_ms() < due || settling(s_overlay_started_ms))
    return;
  s_overlay_reload_due_ms.store(0, std::memory_order_release);
  LOG_INFO("applying NPXS40011 notification overlay reload");
  ReloadRNPSApp("NPXS40011");
}
