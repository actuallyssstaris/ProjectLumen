/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * DualShock 4 in PS5 games, daemon side. A started game is remembered; the
 * service thread follows the Shell Menu's toggle once a second while that
 * game runs: on, it waits for the game's pad library, injects the agent and
 * switches it on through its control page; off, it switches the agent off
 * (the agent restores the game's imports and closes its socket). It also
 * writes the bridge's progress to the log, which the agent (klog only)
 * cannot: agent in, imports hooked, samples arriving, first read answered.
 *
 * Nothing needs doing over rest mode: the agent stays in the suspended game
 * and ShellUI's source picks up again by itself.
 *
 * The feature is a port of PoorDS4 (https://github.com/ItsBlurf/PoorDS4, by
 * ItsBlurf, GPL-3.0-or-later), which builds on Ghostcontrol by StonedModder;
 * see include/onion/ds4_bridge.hpp. PoorDS4's supervisor process, its
 * loader and its rest-mode teardown have no counterpart here.
 */

#include "ds4_service.hpp"

#include "game_agent_host.hpp"
#include "globalconf.hpp"
#include "kbm_service.hpp" /* inject_mutex */

#include <onion/ds4_bridge.hpp>
#include <onion/fps_formula.hpp>
#include <onion/inject_stage.h>
#include <onion/log.h>
#include <onion/notify.h>
#include <onion/proc_query.h>
#include <onion/settings.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <ctime>
#include <mutex>
#include <pthread.h>
#include <string>

extern "C" {
bool Inject_Toolbox(int pid, uint8_t *elf, onion_inject_stage *stage_out);
extern const uint8_t ds4_agent_elf_start[];
extern const int ds4_agent_elf_size;
}

namespace onion::daemon::ds4 {
namespace {

namespace bridge = ::onion::ds4;
using bridge::ControlPage;
using game_agent::game_read;
using game_agent::game_write;

constexpr int kPollMs = 250;
constexpr int kFollowMs = 1000;       /* how often the toggle is looked at */
constexpr int kPadWaitMs = 90 * 1000; /* big games load slowly from disc */
constexpr int kSettleMs = 5 * 1000;   /* let the game finish its own start */
constexpr int kAgentWaitMs = 10 * 1000;
constexpr int kRetireWaitMs = 3 * 1000;
constexpr time_t kEarlyExitS = 30;
constexpr time_t kQuietS = 15; /* bridging this long without a sample: say so */

struct Game {
  pid_t pid = -1;
  std::string title_id;
};

std::mutex s_game_mutex;
std::condition_variable s_game_changed;
Game s_current_game;            /* the running game; pid -1 when none */
uint32_t s_game_generation = 0; /* bumped on every start/exit: ends a serve */

/* Wait up to `ms`; false once a lifecycle event replaced this game. */
bool nap(uint32_t gen, int ms) {
  std::unique_lock<std::mutex> lock(s_game_mutex);
  return !s_game_changed.wait_for(lock, std::chrono::milliseconds(ms),
                                  [gen] { return s_game_generation != gen; });
}

template <typename Ready>
bool wait_until(const Game &game, uint32_t gen, int timeout_ms, Ready ready) {
  for (int waited = 0; waited < timeout_ms; waited += kPollMs) {
    if (ready())
      return true;
    if (!isProcessAlive(game.pid) || !nap(gen, kPollMs))
      return false;
  }
  return ready();
}

/* The agent's control page in the game, by its magic alone: an agent of any
   build can be switched off and retired (the head never changes). First
   where the agent asks for it, which costs one read. */
struct Head {
  uint64_t magic;
};

uint64_t page_at_hint(pid_t pid) {
  Head head{};
  return game_read(pid, bridge::kControlHint, &head, sizeof(head)) &&
                 head.magic == bridge::kControlMagic
             ? bridge::kControlHint
             : 0;
}

uint64_t find_page(pid_t pid) {
  if (const uint64_t page = page_at_hint(pid))
    return page;
  return game_agent::find_page<Head>(
      pid, bridge::kControlBytes,
      [](const Head &head) { return head.magic == bridge::kControlMagic; });
}

uint32_t agent_checksum() {
  static const uint32_t value =
      game_agent::elf_checksum(ds4_agent_elf_start, ds4_agent_elf_size);
  return value;
}

/* PS4 games take a DualShock 4 as it is, and the system's own apps are not
   ours to change: every other title is a PS5 game or PS5 homebrew. */
bool is_game(const std::string &title_id) {
  return !title_id.empty() &&
         !onion::fps::is_ps4_bc_title(title_id.c_str()) &&
         title_id.compare(0, 4, "NPXS") != 0;
}

template <typename Field>
bool write_field(const Game &game, uint64_t page, size_t offset, Field value) {
  return game_write(game.pid, page + offset, &value, sizeof(value));
}

/* The agent's control page once it runs, else 0. */
uint64_t inject_agent(const Game &game, uint32_t gen, time_t *injected_at) {
  const pid_t pid = game.pid;
  if (!wait_until(game, gen, kPadWaitMs, [pid] {
        return game_agent::sprx_loaded(pid, "libScePad.sprx");
      })) {
    LOG_INFO("[ds4] %s pid=%d: no libScePad (or the game left); not injected",
             game.title_id.c_str(), static_cast<int>(pid));
    return 0;
  }
  if (!nap(gen, kSettleMs) || !isProcessAlive(pid))
    return 0;
  bool injected;
  {
    /* libNineS keeps global ptrace state and swaps our authid while it
       works: one injection at a time across the daemon. */
    std::lock_guard<std::mutex> lock(inject_mutex());
    *injected_at = time(nullptr);
    injected = Inject_Toolbox(static_cast<int>(pid),
                              const_cast<uint8_t *>(ds4_agent_elf_start),
                              nullptr);
  }
  if (!injected) {
    LOG_ERROR("[ds4] %s pid=%d: agent injection failed", game.title_id.c_str(),
              static_cast<int>(pid));
    return 0;
  }
  uint64_t page = 0;
  if (!wait_until(game, gen, kAgentWaitMs,
                  [pid, &page] { return (page = find_page(pid)) != 0; })) {
    LOG_ERROR("[ds4] %s pid=%d: agent injected but its control page never "
              "appeared (libScePad's pad calls not found in the game?)",
              game.title_id.c_str(), static_cast<int>(pid));
    return 0;
  }
  write_field(game, page, offsetof(ControlPage, agent_build), agent_checksum());
  LOG_INFO("[ds4] %s pid=%d: agent running, control page 0x%lx",
           game.title_id.c_str(), static_cast<int>(pid),
           static_cast<unsigned long>(page));
  return page;
}

/* An agent another build of the HEN left in the game gives way: it restores
   the imports, closes its socket and drops its page's magic. */
bool retire_agent(const Game &game, uint32_t gen, uint64_t page) {
  LOG_INFO("[ds4] %s pid=%d: retiring the agent of another build",
           game.title_id.c_str(), static_cast<int>(game.pid));
  const pid_t pid = game.pid;
  return write_field(game, page, offsetof(ControlPage, wanted),
                     static_cast<uint32_t>(bridge::kSwitchRetire)) &&
         wait_until(game, gen, kRetireWaitMs, [pid, page] {
           uint64_t magic = 0;
           return game_read(pid, page, &magic, sizeof(magic)) &&
                  magic != bridge::kControlMagic;
         });
}

/* What of the bridge's progress the log already has, for one game. */
struct Progress {
  bool bridging = false, samples = false, handle = false, answered = false;
  bool quiet_logged = false, no_pad_logged = false;
  int32_t error = 0;
  time_t on_since = 0, samples_since = 0;
};

/* One line per step, the first time it is seen. */
void report(const Game &game, const ControlPage &ctl, Progress *p) {
  const char *tid = game.title_id.c_str();
  const int pid = static_cast<int>(game.pid);
  const time_t now = time(nullptr);
  if (ctl.last_error != p->error) {
    p->error = ctl.last_error;
    if (p->error)
      LOG_WARN("[ds4] %s pid=%d: the agent cannot listen on 127.0.0.1:%u "
               "(errno %d); it keeps trying",
               tid, pid, bridge::kPort, p->error);
  }
  if (!p->bridging && (ctl.status & bridge::kStatusBridging)) {
    p->bridging = true;
    if (ctl.hook_count)
      LOG_INFO("[ds4] %s pid=%d: %u pad import slot(s) of the game patched",
               tid, pid, ctl.hook_count);
    else
      LOG_WARN("[ds4] %s pid=%d: no pad import slot patched (the game imports "
               "no pad call by a slot we can see, or the KB+M agent holds them)",
               tid, pid);
  }
  if (!p->samples && ctl.packets) {
    p->samples = true;
    p->samples_since = now;
    LOG_INFO("[ds4] %s pid=%d: DualShock 4 samples arriving from ShellUI "
             "(user 0x%x)",
             tid, pid, static_cast<unsigned>(ctl.user_id));
  }
  if (p->bridging && !p->samples && !p->quiet_logged &&
      now - p->on_since >= kQuietS) {
    p->quiet_logged = true;
    LOG_INFO("[ds4] %s pid=%d: no DualShock 4 sample yet (none connected, or "
             "ShellUI's source is not running; see its [DS4] lines)",
             tid, pid);
  }
  if (p->samples && !p->handle && ctl.handle > 0) {
    p->handle = true;
    LOG_INFO("[ds4] %s pid=%d: the game's pad handle for that user is 0x%x",
             tid, pid, static_cast<unsigned>(ctl.handle));
  }
  if (p->samples && !p->handle && !p->no_pad_logged &&
      now - p->samples_since >= kQuietS) {
    p->no_pad_logged = true;
    LOG_WARN("[ds4] %s pid=%d: the game has no pad open for user 0x%x "
             "(scePadGetHandle finds none)",
             tid, pid, static_cast<unsigned>(ctl.user_id));
  }
  if (!p->answered && ctl.translated) {
    p->answered = true;
    LOG_INFO("[ds4] %s pid=%d: first pad read answered with the DualShock 4 "
             "(%llu controller-information answer(s), %llu read(s) left to "
             "the system)",
             tid, pid, static_cast<unsigned long long>(ctl.info_answers),
             static_cast<unsigned long long>(ctl.intercepted));
    onion_notify(true, "notify.ds4.active");
  }
}

/* Follows the toggle for one game until it leaves. */
void serve(const Game &game, uint32_t gen) {
  const char *tid = game.title_id.c_str();
  const int pid = static_cast<int>(game.pid);
  /* an agent from before we started; the game's mappings are only gone
     through once the switch is on (off, ShellUI sends it nothing anyway) */
  uint64_t page = page_at_hint(game.pid);
  bool searched = false, gave_up = false;
  int switched = -1; /* what the agent was last told: -1 nothing yet */
  time_t injected_at = 0;
  Progress progress;
  do {
    if (!isProcessAlive(game.pid))
      break;
    const bool wanted = g_settings.snapshot().ds4_in_ps5_games;
    if (page && wanted) {
      uint32_t build = 0;
      if (game_read(game.pid, page + offsetof(ControlPage, agent_build), &build,
                    sizeof(build)) &&
          build != agent_checksum()) {
        if (!retire_agent(game, gen, page))
          break;
        page = 0;
        switched = -1;
      }
    }
    if (!page && wanted && !searched) {
      searched = true;
      page = find_page(game.pid);
      continue; /* its build is looked at before anything else */
    }
    if (!page && wanted && !gave_up) {
      page = inject_agent(game, gen, &injected_at);
      gave_up = !page; /* said why; not again for this game */
    }
    if (page && switched != static_cast<int>(wanted)) {
      if (!write_field(game, page, offsetof(ControlPage, wanted),
                       static_cast<uint32_t>(wanted ? bridge::kSwitchOn
                                                    : bridge::kSwitchOff))) {
        LOG_ERROR("[ds4] %s pid=%d: control page not writable", tid, pid);
        break;
      }
      /* a first "off" to an agent we only found is not worth a line */
      if (wanted || switched == 1)
        LOG_INFO("[ds4] %s pid=%d: bridge switched %s", tid, pid,
                 wanted ? "on" : "off");
      switched = wanted;
      progress = Progress{};
      progress.on_since = time(nullptr);
    }
    if (page && wanted) {
      ControlPage ctl{};
      if (game_read(game.pid, page, &ctl, sizeof(ctl)) &&
          ctl.magic == bridge::kControlMagic)
        report(game, ctl, &progress);
    }
  } while (nap(gen, kFollowMs));
  if (injected_at && !isProcessAlive(game.pid) &&
      time(nullptr) - injected_at < kEarlyExitS)
    LOG_WARN("[ds4] %s ended %lds after the agent went in; if it does so "
             "every time, switch \"DualShock 4 in PS5 games\" off",
             tid, static_cast<long>(time(nullptr) - injected_at));
}

void *worker(void *) {
  std::unique_lock<std::mutex> lock(s_game_mutex);
  for (;;) {
    s_game_changed.wait(lock, [] { return s_current_game.pid > 1; });
    const Game game = s_current_game;
    const uint32_t gen = s_game_generation;
    lock.unlock();
    serve(game, gen);
    lock.lock();
    if (s_game_generation == gen) /* it ended by itself: wait for the next */
      s_current_game = Game{};
  }
  return nullptr;
}

/* Callers hold s_game_mutex. */
void ensure_worker_locked() {
  static bool started = false;
  if (started)
    return;
  pthread_t thread = nullptr;
  started = pthread_create(&thread, nullptr, worker, nullptr) == 0;
  if (started)
    pthread_detach(thread);
  else
    LOG_ERROR("[ds4] service thread creation failed");
}

class Subscriber final : public onion::lifecycle::ISubscriber {
public:
  /* early: nothing slow here, and a failing AppJailbreak (10) stops dispatch */
  int priority() const noexcept override { return 6; }

  bool on_event(const onion::lifecycle::Event &event) noexcept override {
    const onion::lifecycle::BigApp &app = event.app;
    std::lock_guard<std::mutex> lock(s_game_mutex);
    if (event.type == onion::lifecycle::EventType::BigAppExited) {
      if (s_current_game.pid == app.pid) {
        s_current_game = Game{};
        ++s_game_generation;
        s_game_changed.notify_all();
      }
      return true;
    }
    ++s_game_generation; /* a new Big App ends the previous one's serve */
    s_current_game = is_game(app.title_id) ? Game{app.pid, app.title_id} : Game{};
    if (s_current_game.pid > 1)
      ensure_worker_locked();
    s_game_changed.notify_all();
    return true;
  }
};

} // namespace

onion::lifecycle::ISubscriber &subscriber() {
  static Subscriber value;
  return value;
}

} // namespace onion::daemon::ds4
