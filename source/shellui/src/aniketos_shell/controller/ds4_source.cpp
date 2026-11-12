/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * DualShock 4 in PS5 games, the source (see ds4_source.hpp).
 *
 * How the controller is told apart (scePadGetDeviceId + scePadGetDeviceInfo:
 * vendor and product, else scePadIsDS4Connected), what a sample becomes for
 * the game and how a controller that drops out is bridged over follow
 * PoorDS4 0.2.0 (https://github.com/ItsBlurf/PoorDS4, by ItsBlurf,
 * GPL-3.0-or-later; payload/wireless_ds4.c, source_device_discovery.h,
 * game_pad_bridge_main.c), which builds on Ghostcontrol by StonedModder.
 * PoorDS4 reads the controller from a thread it injects into SceRemotePlay;
 * this HEN already lives in ShellUI, which reads controllers itself.
 */
#include "aniketos_shell/controller/ds4_source.hpp"

#include "aniketos_shell/input/pad_reader.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "shellui_types.hpp"

#include <onion/ds4_bridge.hpp>
#include <onion/log.h>

#include <ps5/kernel.h>

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

extern "C" {
int scePadOpen(int user_id, int type, int index, const void *param);
int scePadClose(int handle);
int scePadReadState(int handle, void *data);
int scePadGetHandle(int user_id, int type, int index);
int scePadGetDeviceId(int handle, void *device_id);
int sceUserServiceGetLoginUserIdList(int32_t users[4]);
}

namespace Ds4Source {
namespace {

using namespace onion::ds4;
using AniketosUI::MonotonicMs;
using AniketosUI::SleepMs;

constexpr long kSampleMs = 4;    /* a DualShock 4 reports about every 4-8 ms */
constexpr long kIdleMs = 250;    /* nothing to send */
constexpr uint64_t kSurveyMs = 1000; /* who is signed in, with what */

std::atomic<bool> s_running{false};
std::atomic<bool> s_stop{false};

/* libScePad calls this module does not link: looked up by name, absent on a
   firmware without them (the other one then decides alone). */
int (*s_device_info)(int device_id, void *info);
int (*s_is_ds4)(int handle);

void resolve() {
  static bool done;
  if (done)
    return;
  done = true;
  uint32_t pad = 0;
  if (kernel_dynlib_handle(getpid(), "libScePad.sprx", &pad) != 0 || !pad) {
    LOG_WARN("[DS4] libScePad.sprx not found in ShellUI");
    return;
  }
  s_device_info = reinterpret_cast<decltype(s_device_info)>(
      kernel_dynlib_dlsym(getpid(), pad, "scePadGetDeviceInfo"));
  s_is_ds4 = reinterpret_cast<decltype(s_is_ds4)>(
      kernel_dynlib_dlsym(getpid(), pad, "scePadIsDS4Connected"));
  LOG_INFO("[DS4] libScePad: scePadGetDeviceInfo=%p scePadIsDS4Connected=%p",
           reinterpret_cast<void *>(s_device_info),
           reinterpret_cast<void *>(s_is_ds4));
}

/* One signed-in user's controller. */
struct Pad {
  int user = -1;
  int handle = -1;
  bool owned = false; /* we opened it: ours to close */
  bool ds4 = false;
  bool sending = false; /* said so in the log */
  bool input_seen = false; /* its first button in this game, also said */
  Feed feed = Feed::Sample; /* what the last read became */
  uint16_t vendor = 0, product = 0;
  uint32_t sequence = 0;
  uint64_t dropped_at_ms = 0;
  PadData last{};
};

void release(Pad &pad) {
  if (pad.handle >= 0 && pad.owned)
    (void)scePadClose(pad.handle);
  pad.handle = -1;
  pad.owned = false;
}

/* The vendor and product say; where the console does not give them, its own
   "is a DualShock 4" call does (a positive value on 11.60, not 1). */
bool is_dualshock4(Pad &pad) {
  int32_t device = -1;
  uint8_t info[256] = {};
  pad.vendor = pad.product = 0;
  if (s_device_info && scePadGetDeviceId(pad.handle, &device) == 0 &&
      device >= 0 && s_device_info(device, info) == 0) {
    memcpy(&pad.vendor, info + 16, sizeof(pad.vendor));
    memcpy(&pad.product, info + 18, sizeof(pad.product));
    if (pad.vendor || pad.product)
      return IsDualShock4(pad.vendor, pad.product);
  }
  return s_is_ds4 && s_is_ds4(pad.handle) > 0;
}

/* Who is signed in and what they hold. A pad somebody in ShellUI has open is
   borrowed; the others are opened here and closed again. A second open of
   the same pad is refused, so the pad of the user in front is left to the
   shortcut reader whenever that one is looking for a pad. */
void survey(Pad (&pads)[kMaxPads]) {
  int32_t users[kMaxPads] = {-1, -1, -1, -1};
  if (sceUserServiceGetLoginUserIdList(users) != 0)
    for (int32_t &user : users)
      user = -1;
  int front = -1;
  (void)sceUserServiceGetForegroundUser(&front);
  const bool reader_waits = AniketosShell::Input::ActivePadHandle() < 0;
  for (int i = 0; i < kMaxPads; ++i) {
    Pad &pad = pads[i];
    if (pad.user != users[i] ||
        (pad.owned && pad.user == front && reader_waits)) {
      release(pad);
      const int user = users[i];
      pad = Pad{};
      pad.user = user;
    }
    if (pad.user < 0)
      continue;
    if (pad.handle < 0) {
      pad.handle = scePadGetHandle(pad.user, 0, 0);
      if (pad.handle < 0 && !(pad.user == front && reader_waits)) {
        pad.handle = scePadOpen(pad.user, 0, 0, nullptr);
        pad.owned = pad.handle >= 0;
      }
      if (pad.handle < 0)
        continue;
    }
    const bool ds4 = is_dualshock4(pad);
    if (ds4 != pad.ds4) {
      pad.ds4 = ds4;
      pad.sending = pad.input_seen = false;
      LOG_INFO("[DS4] user 0x%x: %s (handle 0x%x, device %04x:%04x)", pad.user,
               ds4 ? "DualShock 4 found" : "no DualShock 4 any more",
               static_cast<unsigned>(pad.handle), pad.vendor, pad.product);
    }
  }
}

/* One sample of a DualShock 4 to the game; false: nothing was sent. */
bool send_sample(Pad &pad, int fd, const sockaddr_in &to, uint64_t now_ms) {
  PadData data{};
  if (scePadReadState(pad.handle, &data) != 0) {
    release(pad); /* the handle went: the next survey gets a new one */
    return false;
  }
  Packet packet{};
  const Feed feed = FeedFor(data.connected != 0, now_ms, &pad.dropped_at_ms);
  if (feed != pad.feed) { /* rare: one line per change */
    pad.feed = feed;
    LOG_INFO("[DS4] user 0x%x: the DualShock 4 %s", pad.user,
             feed == Feed::Sample    ? "is connected again"
             : feed == Feed::Neutral ? "dropped out; the game is told nothing "
                                       "is pressed while it may come back"
                                     : "stayed away; the game now sees it "
                                       "disconnected");
  }
  switch (feed) {
  case Feed::None:
    return false;
  case Feed::Neutral:
    NeutralSample(&packet.pad, pad.last);
    break;
  case Feed::Sample:
    NormalizeSample(&data);
    pad.last = packet.pad = data;
    break;
  }
  packet.magic = kPacketMagic;
  packet.version = kPacketVersion;
  packet.size = sizeof(packet);
  packet.user_id = pad.user;
  if (++pad.sequence == 0)
    ++pad.sequence;
  packet.sequence = pad.sequence;
  if (sendto(fd, &packet, sizeof(packet), 0,
             reinterpret_cast<const sockaddr *>(&to), sizeof(to)) < 0)
    return false; /* no agent listening yet is not an error worth a line */
  if (!pad.sending) {
    pad.sending = true;
    LOG_INFO("[DS4] user 0x%x: sending the DualShock 4 to the game "
             "(127.0.0.1:%u)",
             pad.user, kPort);
  }
  /* proof that ShellUI reads the controller while the game has the screen */
  if (!pad.input_seen && feed == Feed::Sample && data.buttons) {
    pad.input_seen = true;
    LOG_INFO("[DS4] user 0x%x: first button read while the game runs "
             "(buttons 0x%08x%s)",
             pad.user, data.buttons,
             (data.buttons & kPadIntercepted)
                 ? ": ShellUI's own read is held by the system"
                 : "");
  }
  return true;
}

void *thread_main(void *) {
  LOG_INFO("[DS4] source started");
  resolve();
  sockaddr_in to{};
  to.sin_len = sizeof(to);
  to.sin_family = AF_INET;
  to.sin_port = htons(kPort);
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int fd = -1;
  Pad pads[kMaxPads];
  bool game = false, no_socket = false;
  uint64_t survey_at = 0;
  while (!s_stop.load(std::memory_order_acquire)) {
    const uint64_t now = MonotonicMs();
    if (now >= survey_at) {
      survey_at = now + kSurveyMs;
      const bool running = sceSystemServiceGetAppIdOfRunningBigApp &&
                           sceSystemServiceGetAppIdOfRunningBigApp() >= 0;
      if (running != game) {
        game = running;
        for (Pad &pad : pads) /* said again for the next game */
          pad.sending = pad.input_seen = false;
      }
      survey(pads);
    }
    bool sent = false;
    if (game) {
      if (fd < 0 && (fd = socket(AF_INET, SOCK_DGRAM, 0)) < 0 && !no_socket) {
        no_socket = true; /* said once; tried again every round */
        LOG_ERROR("[DS4] no socket (errno %d)", errno);
      }
      for (Pad &pad : pads)
        if (fd >= 0 && pad.ds4 && pad.handle >= 0)
          sent |= send_sample(pad, fd, to, now);
    }
    SleepMs(sent ? kSampleMs : kIdleMs);
  }
  for (Pad &pad : pads)
    release(pad);
  if (fd >= 0)
    close(fd);
  LOG_INFO("[DS4] source stopped");
  s_running.store(false, std::memory_order_release);
  return nullptr;
}

} // namespace

void Tick() {
  if (!g_settings.ds4_in_ps5_games) {
    s_stop.store(true, std::memory_order_relaxed);
    return;
  }
  static uint64_t retry_at; /* a thread that would not start: every 5 s */
  if (MonotonicMs() < retry_at ||
      s_running.exchange(true, std::memory_order_acq_rel))
    return;
  s_stop.store(false, std::memory_order_relaxed);
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, thread_main, nullptr) != 0) {
    s_running.store(false, std::memory_order_release);
    retry_at = MonotonicMs() + 5000;
    LOG_ERROR("[DS4] source thread not created");
    return;
  }
  pthread_detach(thread);
}

} // namespace Ds4Source
