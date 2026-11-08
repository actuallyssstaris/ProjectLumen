#include "aniketos_shell/hardware/pad_speaker.hpp"

#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <onion/log.h>
#include <onion/settings.hpp>

#include <ps5/kernel.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

extern "C" {
int sceKernelOpenEventFlag(void **flag, const char *name);
int sceKernelWaitEventFlag(void *flag, uint64_t pattern, uint32_t mode,
                           uint64_t *result, uint32_t *timeout_us);
int sceKernelCloseEventFlag(void *flag);
}

namespace PadSpeaker {
namespace {

namespace Diag = X5Guard::Diag;

constexpr int kPortPadSpeaker = 4;   /* sceAudioOutOpen port type */
constexpr unsigned kFloatMono = 3;   /* sceAudioOutOpen data format */
constexpr unsigned kFrames = 256;    /* the server's tick, 5.3 ms at 48 kHz */
constexpr unsigned kRate = 48000;
/* The capture rings: the final stereo mix, and the pad speakers' own
   stream, which only exists where the server mixes them into the first. */
constexpr int kCaptureFull = 0;
constexpr int kCapturePadSpeaker = 8;
/* one tick of the ring: stereo float32 */
constexpr uint32_t kPeriodBytes = kFrames * 2 * sizeof(float);
constexpr uint32_t kRingHeader = 0x10; /* a 16-byte header, then data */
constexpr size_t kMinimumRingBytes = 0x1000;
constexpr uint32_t kWaitOrClear = 0x22; /* as the capture service waits */

using OpenFn = int (*)(int user, int type, int index, unsigned length,
                       unsigned rate, unsigned format);
using OutputFn = int (*)(int port, const void *samples);
using CloseFn = int (*)(int port);
using InitFn = int (*)();
/* libSceAudioOut's request for a capture ring: maps it read-only */
using CaptureFn = int (*)(int type, void **address, size_t *size);

struct Api {
  OpenFn open = nullptr;
  OutputFn output = nullptr;
  CloseFn close = nullptr;
  CaptureFn capture = nullptr;
};
Api s_api;
bool s_resolved = false;
/* the text could not be made readable (seen right at ShellUI start-up on
   13.42): resolve() tries again a few times */
bool s_text_busy = false;
int s_resolve_tries = 0;
time_t s_resolve_at = 0;

std::atomic<bool> s_running{false};
std::atomic<bool> s_stop{false};
time_t s_retry_at = 0;
/* "part of the mix" is a property of this ShellUI: retried slowly, said once */
std::atomic<int> s_retry_seconds{5};
bool s_warned_mixed = false;

/* libkernel's description of a loaded module (sceKernelGetModuleInfo). */
struct ModuleInfo {
  uint64_t size;
  char name[256];
  struct {
    uint64_t address;
    uint32_t size;
    int32_t prot;
  } segments[4];
  uint32_t segment_count;
  uint8_t fingerprint[20];
};
static_assert(sizeof(ModuleInfo) == 0x160);

const uint8_t *find_bytes(const uint8_t *from, size_t length, const void *needle,
                    size_t needle_length) {
  for (size_t i = 0; i + needle_length <= length; ++i)
    if (std::memcmp(from + i, needle, needle_length) == 0)
      return from + i;
  return nullptr;
}

/* The capture request has no known export name: it is the function that
   formats "socket_audio_%d" (the socket the server hands the ring's fd
   over) and invokes server method 0x6e (0x6f on 13.42). Its code is
   execute-only, so the text is made readable for the search and set back
   afterwards. `evidence` says how far the search got. */
CaptureFn find_capture(uint32_t module, std::string &evidence) {
  using GetModuleInfoFn = int (*)(uint32_t handle, ModuleInfo *info);
  uint32_t kernel = 0;
  bool kernel_found = false;
  {
    Diag::Probe probe; /* libkernel.sprx is the fallback */
    kernel_found = Diag::Note(
        Diag::Kind::Other, "module libkernel_sys.sprx",
        kernel_dynlib_handle(getpid(), "libkernel_sys.sprx", &kernel) == 0);
  }
  if (!kernel_found &&
      !Diag::Note(Diag::Kind::Other, "module libkernel.sprx",
                  kernel_dynlib_handle(getpid(), "libkernel.sprx", &kernel) == 0,
                  "neither libkernel_sys.sprx nor libkernel.sprx has a handle")) {
    evidence = "no libkernel handle";
    return nullptr;
  }
  const auto get_info = reinterpret_cast<GetModuleInfoFn>(
      kernel_dynlib_dlsym(getpid(), kernel, "sceKernelGetModuleInfo"));
  if (!Diag::Note(Diag::Kind::Symbol, "libkernel: sceKernelGetModuleInfo",
                  get_info != nullptr, "libkernel handle found, not exported")) {
    evidence = "no sceKernelGetModuleInfo";
    return nullptr;
  }
  ModuleInfo info{};
  info.size = sizeof(info);
  const int info_result = get_info(module, &info);
  if (info_result != 0 || info.segment_count == 0 || info.segment_count > 4) {
    char detail[96];
    std::snprintf(detail, sizeof(detail),
                  "sceKernelGetModuleInfo 0x%x, %u segments", info_result,
                  info.segment_count);
    evidence = detail;
    return nullptr;
  }
  const uint8_t *text = nullptr, *name = nullptr;
  size_t text_size = 0;
  int text_prot = 0;
  for (uint32_t i = 0; i < info.segment_count; ++i) {
    const auto *start = reinterpret_cast<const uint8_t *>(
        info.segments[i].address);
    if (info.segments[i].prot & PROT_EXEC) {
      text = start;
      text_size = info.segments[i].size;
      text_prot = info.segments[i].prot;
    } else if (!name && (info.segments[i].prot & PROT_READ)) {
      name = find_bytes(start, info.segments[i].size, "socket_audio_%d", 16);
    }
  }
  const int protect =
      text && name ? kernel_mprotect(getpid(), reinterpret_cast<intptr_t>(text),
                                     text_size, PROT_READ | PROT_EXEC)
                   : -1;
  const bool readable = protect == 0;
  s_text_busy = text && name && !readable;
  CaptureFn found = nullptr;
  const uint8_t *reference = nullptr;
  bool prologue = false;
  uint32_t last_esi = 0; /* the last mov esi, imm32 seen before a reference */
  for (size_t i = 0; readable && !found && i + 7 <= text_size; ++i) {
    /* lea reg, [rip + disp32] pointing at the name */
    if ((text[i] & 0xfb) != 0x48 || text[i + 1] != 0x8d ||
        (text[i + 2] & 0xc7) != 0x05)
      continue;
    int32_t displacement;
    std::memcpy(&displacement, text + i + 3, 4);
    if (text + i + 7 + displacement != name)
      continue;
    reference = text + i;
    for (size_t start = i; start > 0 && i - start < 0x400; --start) {
      if (std::memcmp(text + start, "\x55\x48\x89\xe5", 4) != 0)
        continue;
      prologue = true;
      /* mov esi, <method>: 0x6e on 11.40, 0x6f on 13.42 (the server's
         method table grows), so any number from 0x6e up to 0xff */
      for (size_t at = start; !found && at + 5 <= i; ++at) {
        if (text[at] != 0xbe)
          continue;
        std::memcpy(&last_esi, text + at + 1, 4);
        if (text[at + 1] >= 0x6e &&
            std::memcmp(text + at + 2, "\x00\x00\x00", 3) == 0)
          found = reinterpret_cast<CaptureFn>(const_cast<uint8_t *>(text + start));
      }
      break;
    }
  }
  if (readable)
    (void)kernel_mprotect(getpid(), reinterpret_cast<intptr_t>(text),
                          text_size, text_prot);
  /* which step another firmware's library no longer matches */
  char detail[128];
  if (!text || !name)
    std::snprintf(detail, sizeof(detail), "%s, %s",
                  text ? "text found" : "no executable segment",
                  name ? "string found" : "no socket_audio_%d string");
  else if (!readable)
    std::snprintf(detail, sizeof(detail),
                  "string found, text not readable (mprotect 0x%x)", protect);
  else if (!reference)
    std::snprintf(detail, sizeof(detail), "string found, no lea references it");
  else if (!prologue)
    std::snprintf(detail, sizeof(detail),
                  "string found, lea found, no prologue within 0x400");
  else
    std::snprintf(detail, sizeof(detail),
                  "string found, lea found, prologue found, no mov esi >= 0x6e "
                  "(last mov esi 0x%x)",
                  last_esi);
  evidence = detail;
  return found;
}

bool resolve() {
  if (s_resolved)
    return s_api.capture != nullptr;
  const time_t now = std::time(nullptr);
  if (now < s_resolve_at)
    return false;
  s_resolve_at = now + 5;
  s_resolved = true;
  Diag::Scope scope("PadSpeaker");
  uint32_t module = 0;
  if (!Diag::Note(Diag::Kind::Other, "module libSceAudioOut.sprx",
                  kernel_dynlib_handle(getpid(), "libSceAudioOut.sprx",
                                       &module) == 0,
                  "not loaded in ShellUI")) {
    Diag::FeatureOff("PadSpeaker", "libSceAudioOut.sprx not loaded");
    return false;
  }
  auto symbol = [&](const char *name) {
    return reinterpret_cast<void *>(
        kernel_dynlib_dlsym(getpid(), module, name));
  };
  s_api.open = reinterpret_cast<OpenFn>(symbol("sceAudioOutOpen"));
  s_api.output = reinterpret_cast<OutputFn>(symbol("sceAudioOutOutput"));
  s_api.close = reinterpret_cast<CloseFn>(symbol("sceAudioOutClose"));
  Diag::Note(Diag::Kind::Symbol, "libSceAudioOut: sceAudioOutOpen",
             s_api.open != nullptr, "module loaded, not exported");
  Diag::Note(Diag::Kind::Symbol, "libSceAudioOut: sceAudioOutOutput",
             s_api.output != nullptr, "module loaded, not exported");
  Diag::Note(Diag::Kind::Symbol, "libSceAudioOut: sceAudioOutClose",
             s_api.close != nullptr, "module loaded, not exported");
  const auto init = reinterpret_cast<InitFn>(symbol("sceAudioOutInit"));
  {
    Diag::Probe probe; /* optional: ShellUI has initialised it already */
    Diag::Note(Diag::Kind::Symbol, "libSceAudioOut: sceAudioOutInit",
               init != nullptr);
  }
  if (init)
    (void)init(); /* already done by ShellUI: harmless */
  if (!s_api.open || !s_api.output || !s_api.close) {
    Diag::FeatureOff("PadSpeaker",
                     "sceAudioOutOpen/Output/Close not all exported");
  } else {
    std::string evidence;
    s_api.capture = find_capture(module, evidence);
    const bool retry = !s_api.capture && s_text_busy && ++s_resolve_tries < 12;
    if (retry)
      s_resolved = false;
    if (s_text_busy)
      evidence += ", try " + std::to_string(s_resolve_tries) + " of 12";
    if (retry) {
      Diag::Probe probe; /* tried again in 5 s: only the last try counts */
      Diag::Note(Diag::Kind::Pattern, "libSceAudioOut: capture", false,
                 evidence);
    } else if (!Diag::Note(Diag::Kind::Pattern, "libSceAudioOut: capture",
                           s_api.capture != nullptr, evidence)) {
      Diag::FeatureOff("PadSpeaker",
                       "capture request not found in libSceAudioOut");
    }
  }
  LOG_INFO("[PADSPK] open=%p output=%p capture=%p",
           reinterpret_cast<void *>(s_api.open),
           reinterpret_cast<void *>(s_api.output),
           reinterpret_cast<void *>(s_api.capture));
  return s_api.capture != nullptr;
}

void relay(const uint8_t *ring, size_t mapped_size, void *flag, int port,
           int user) {
  const uint32_t ring_size = *reinterpret_cast<const volatile uint32_t *>(ring);
  /* +8: timestamp, +0xc: committed write position, stored together */
  const auto *commit = reinterpret_cast<const volatile uint64_t *>(ring + 8);
  uint32_t read = static_cast<uint32_t>(*commit >> 32);
  /* found by pattern, so another firmware's layout can land here */
  char layout[96];
  std::snprintf(layout, sizeof(layout),
                "header size 0x%x, write 0x%x, mapped 0x%zx", ring_size, read,
                mapped_size);
  if (!Diag::Note(Diag::Kind::Pattern, "libSceAudioOut: capture ring layout",
                  ring_size <= mapped_size &&
                      ring_size >= kRingHeader + kPeriodBytes &&
                      read >= kRingHeader && read < ring_size,
                  layout))
    return;
  const uint32_t data = ring_size - kRingHeader;
  static float out[2][kFrames];
  float in[kFrames * 2];
  unsigned idle = 0;
  for (unsigned k = 0, tick = 1; !s_stop.load(std::memory_order_relaxed);
       k ^= 1, ++tick) {
    /* about once a second: the port only reaches the controller of the user
       it was opened for, so another foreground user needs a new port */
    int foreground = -1;
    if (tick % 188 == 0 &&
        (sceUserServiceGetForegroundUser(&foreground) != 0 ||
         foreground != user))
      return;
    uint32_t write = 0, available = 0;
    for (int tries = 0;; ++tries) {
      write = static_cast<uint32_t>(*commit >> 32);
      if (write < kRingHeader || write >= ring_size)
        return; /* not a ring this code understands */
      available = write >= read ? write - read : data - (read - write);
      if (available >= kPeriodBytes || tries > 20)
        break;
      uint32_t timeout = 2000;
      if (!flag || sceKernelWaitEventFlag(flag, 1ull << 40, kWaitOrClear,
                                          nullptr, &timeout) != 0)
        usleep(1000);
    }
    if (available < kPeriodBytes) {
      /* the server writes every tick, silence included: a ring left still for
         seconds is not the one it fills now, so ask for the ring again */
      if (++idle == 50) {
        LOG_WARN("[PADSPK] the mix ring is not being written");
        return;
      }
      std::memset(out[k], 0, sizeof(out[k])); /* nothing plays: silence */
    } else {
      idle = 0;
      if (available > 4 * kPeriodBytes) /* fell behind: one tick late at most */
        read = write >= kRingHeader + kPeriodBytes ? write - kPeriodBytes
                                                   : write + data - kPeriodBytes;
      const uint32_t first = std::min(ring_size - read, kPeriodBytes);
      std::memcpy(in, ring + read, first);
      std::memcpy(reinterpret_cast<uint8_t *>(in) + first, ring + kRingHeader,
                  kPeriodBytes - first);
      read += kPeriodBytes;
      if (read >= ring_size)
        read -= data;
      /* stereo to mono, at the chosen loudness; read once per tick */
      const float gain =
          0.5f * std::clamp(g_settings.pad_speaker_volume, 0, 100) / 100.0f;
      for (unsigned i = 0; i < kFrames; ++i)
        out[k][i] = gain * (in[2 * i] + in[2 * i + 1]);
    }
    /* blocks until the speaker wants the next tick: this paces the loop */
    const int played = s_api.output(port, out[k]);
    if (played < 0) {
      LOG_WARN("[PADSPK] speaker output 0x%x", played);
      return;
    }
  }
}

/* The found capture request answering with a usable ring is what shows the
   pattern matched the right function. */
bool note_ring(int result, const void *ring, size_t size) {
  const bool ok = result == 0 && ring && size >= kMinimumRingBytes;
  char detail[96] = "";
  if (result != 0 || !ring)
    std::snprintf(detail, sizeof(detail), "capture(0) returned 0x%x, ring %s",
                  result, ring ? "mapped" : "missing");
  else if (!ok)
    std::snprintf(detail, sizeof(detail), "ring too small: 0x%zx", size);
  return Diag::Note(Diag::Kind::Other, "libSceAudioOut: capture ring", ok,
                    detail);
}

void *thread_main(void *) {
  Diag::Scope scope("PadSpeaker");
  void *pad_ring = nullptr, *ring = nullptr;
  size_t pad_ring_size = 0, ring_size = 0;
  void *flag = nullptr;
  int user = -1, port = -1;
  /* Where the pad speakers are mixed into the final mix, relaying it would
     feed the speaker back into itself. */
  int result = s_api.capture(kCapturePadSpeaker, &pad_ring, &pad_ring_size);
  if (result == 0 && pad_ring) {
    munmap(pad_ring, pad_ring_size);
    s_retry_seconds.store(60, std::memory_order_relaxed);
    if (!s_warned_mixed) {
      LOG_WARN("[PADSPK] the pad speaker is part of the mix here: not relaying");
      Diag::FeatureOff("PadSpeaker", "the pad speaker is part of the console "
                                     "mix here (capture type 8 answered)");
    }
    s_warned_mixed = true;
  } else if (result = s_api.capture(kCaptureFull, &ring, &ring_size),
             !note_ring(result, ring, ring_size)) {
    if (result != 0 || !ring)
      ring = nullptr;
  } else if (sceUserServiceGetForegroundUser(&user) != 0 || user <= 0 ||
             (port = s_api.open(user, kPortPadSpeaker, 0, kFrames, kRate,
                                kFloatMono)) < 0) {
    LOG_WARN("[PADSPK] no speaker port user=0x%x port=0x%x", user, port);
  } else {
    if (!Diag::Note(Diag::Kind::Other, "event flag /evf_acap.full",
                    sceKernelOpenEventFlag(&flag, "/evf_acap.full") == 0,
                    "not opened"))
      flag = nullptr; /* polls every millisecond instead */
    LOG_INFO("[PADSPK] relaying ring=%zu user=0x%x", ring_size, user);
    relay(static_cast<const uint8_t *>(ring), ring_size, flag, port, user);
    s_api.output(port, nullptr); /* lets the last tick play */
    s_api.close(port);
    if (flag)
      sceKernelCloseEventFlag(flag);
    LOG_INFO("[PADSPK] stopped");
  }
  if (ring)
    munmap(ring, ring_size);
  s_running.store(false, std::memory_order_release);
  return nullptr;
}

} // namespace

void Tick() {
  const bool wanted = g_settings.pad_speaker_mirror;
  if (!wanted) {
    s_stop.store(true, std::memory_order_relaxed);
    return;
  }
  if (s_running.load(std::memory_order_acquire))
    return;
  /* a relay that ended on its own (another user, no ring) retries slowly;
     resolve() is cached, so a console without the calls costs no clock read */
  if (!resolve())
    return;
  const time_t now = std::time(nullptr);
  if (now < s_retry_at)
    return;
  s_retry_at = now + s_retry_seconds.load(std::memory_order_relaxed);
  s_stop.store(false, std::memory_order_relaxed);
  s_running.store(true, std::memory_order_release);
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, thread_main, nullptr) != 0) {
    s_running.store(false, std::memory_order_release);
    return;
  }
  pthread_detach(thread);
}

} // namespace PadSpeaker
