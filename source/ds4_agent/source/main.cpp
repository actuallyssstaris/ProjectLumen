/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * DualShock 4 agent: inside a PS5 game, the game's pad calls answered with a
 * DualShock 4.
 *
 * A PS5 game is given a DualShock 4 as a pad that is not connected. ShellUI
 * reads the real controller and sends its samples here (one datagram each,
 * onion/ds4_bridge.hpp); every pad import slot of the game's own modules is
 * pointed at a hook that calls libScePad and, for the handle of a user whose
 * DualShock 4 is being sent, answers with the sample instead. Every other
 * handle, and every call while no sample is fresh, is libScePad's alone.
 *
 * Which calls are answered and how (state and queued reads, controller
 * information, trigger effects) follows PoorDS4 0.2.0
 * (https://github.com/ItsBlurf/PoorDS4, by ItsBlurf, GPL-3.0-or-later;
 * payload/wireless_ds4.c: game_pad_*_stub), which builds on Ghostcontrol by
 * StonedModder. PoorDS4 finds the handle's user in libScePad's private
 * client table, by firmware; here the user is asked for by scePadGetHandle.
 *
 * The daemon switches the agent through its control page. main never
 * returns: a payload's main returning ends the process, which is the game.
 */
#include <arpa/inet.h>
#include <atomic>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>

#include <onion/ds4_bridge.hpp>
#include <onion/game_agent.hpp>
#include <onion/kbm_types.hpp>

namespace {

using namespace onion::ds4;
using namespace onion::game_agent;

/* ---- log (klog; a handful of lines per game) ---------------------------- */

int (*s_out)(int, const char *);

__attribute__((format(printf, 1, 2))) void Log(const char *fmt, ...) {
  if (!s_out)
    return;
  char line[256];
  int n = snprintf(line, sizeof(line), "[DS4-AGENT] ");
  va_list ap;
  va_start(ap, fmt);
  n += vsnprintf(line + n, sizeof(line) - n - 1, fmt, ap);
  va_end(ap);
  if (n > static_cast<int>(sizeof(line)) - 2)
    n = sizeof(line) - 2;
  line[n] = '\n';
  line[n + 1] = 0;
  s_out(0, line);
}

uint64_t NowUs() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<uint64_t>(t.tv_sec) * 1000000u +
         static_cast<uint64_t>(t.tv_nsec) / 1000u;
}

/* ---- libScePad ---------------------------------------------------------- */

/* The pad calls a game makes that a "disconnected" controller would fail.
   The first four are the reads the KB+M agent hooks too, in its order
   (ControlPage.read_hooks). */
enum Call : uint32_t {
  kReadState,
  kRead,
  kReadStateExt,
  kReadExt,
  kDataInternal,
  kInfo,
  kExtInfo,
  kTriggerState,
  kSetTrigger,
  kCallCount,
};
constexpr struct {
  const char *name, *nid;
} kCalls[kCallCount] = {
    {"scePadReadState", "YndgXqQVV7c"},
    {"scePadRead", "q1cHNfGycLI"},
    {"scePadReadStateExt", "5Wf4q349s+Q"},
    {"scePadReadExt", "QjwkT2Ycmew"},
    {"scePadGetDataInternal", "Uq6LgTJEmQs"},
    {"scePadGetControllerInformation", "gjP9-KQzoUk"},
    {"scePadGetExtControllerInformation", "hGbf2QTBmqc"},
    {"scePadGetTriggerEffectState", "znaWI0gpuo8"},
    {"scePadSetTriggerEffect", "2JgFB2n9oUM"},
};
static_assert(kReadExt + 1 == kLayerReads, "the KB+M agent's four reads");

uint64_t s_real[kCallCount]; /* libScePad's functions, 0 when it has none */
uint64_t s_hook[kCallCount]; /* ours, same order */
int32_t (*s_get_handle)(int32_t user, int32_t type, int32_t index);

/* ---- state -------------------------------------------------------------- */

ControlPage *s_ctl;
std::atomic<bool> s_bridging{false}; /* false: every hook is libScePad's */

/* One DualShock 4 user's samples. The receiver writes (seqlock on `lock`),
   game threads read; `handle` is that user's pad in this game. */
struct Feed {
  std::atomic<int32_t> user{-1};
  std::atomic<int32_t> handle{-1};
  std::atomic<uint32_t> lock{0};      /* odd while the receiver writes */
  std::atomic<uint32_t> delivered{0}; /* sequence the queued read last gave */
  PadData pad;
  uint32_t sequence;
  uint64_t received_us;
};
Feed s_feeds[kMaxPads];

/* The fresh sample for a game handle; false: the call stays libScePad's. */
bool sample_for(int32_t handle, PadData *pad, uint32_t *sequence, Feed **feed) {
  if (handle <= 0 || !s_bridging.load(std::memory_order_relaxed))
    return false;
  for (Feed &f : s_feeds) {
    if (f.handle.load(std::memory_order_relaxed) != handle)
      continue;
    for (int tries = 0; tries < 8; ++tries) {
      const uint32_t before = f.lock.load(std::memory_order_acquire);
      if (before & 1)
        continue;
      memcpy(pad, &f.pad, sizeof(*pad));
      const uint32_t sent = f.sequence;
      const uint64_t at = f.received_us;
      std::atomic_thread_fence(std::memory_order_acquire);
      if (f.lock.load(std::memory_order_relaxed) != before)
        continue;
      if (NowUs() - at > kSampleLifeUs)
        return false; /* the source went quiet: the real pad again */
      *sequence = sent;
      *feed = &f;
      return true;
    }
    return false;
  }
  return false;
}

void count_read(bool translated) {
  __atomic_fetch_add(translated ? &s_ctl->translated : &s_ctl->intercepted, 1,
                     __ATOMIC_RELAXED);
}

/* ---- hooks (game threads: no locks, no heap, no blocking) --------------- */

template <Call C> int32_t hook_state(int32_t handle, void *data) {
  using Fn = int32_t (*)(int32_t, void *);
  const int32_t rc = reinterpret_cast<Fn>(s_real[C])(handle, data);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  if (!data || !sample_for(handle, &pad, &sequence, &feed))
    return rc;
  bool translated;
  const int32_t answer = AnswerState(rc, data, pad, &translated);
  count_read(translated);
  return answer;
}

template <Call C> int32_t hook_queue(int32_t handle, void *data, int32_t num) {
  using Fn = int32_t (*)(int32_t, void *, int32_t);
  const int32_t rc = reinterpret_cast<Fn>(s_real[C])(handle, data, num);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  /* a capacity outside 1..64 is the caller's error: libScePad answers it */
  if (!data || num < 1 || num > 64 ||
      !sample_for(handle, &pad, &sequence, &feed))
    return rc;
  uint32_t delivered = feed->delivered.load(std::memory_order_relaxed);
  bool translated;
  const int32_t answer =
      AnswerQueue(rc, data, pad, sequence, &delivered, &translated);
  feed->delivered.store(delivered, std::memory_order_relaxed);
  if (answer != 0)
    count_read(translated);
  return answer;
}

template <Call C> int32_t hook_info(int32_t handle, void *info) {
  using Fn = int32_t (*)(int32_t, void *);
  const int32_t rc = reinterpret_cast<Fn>(s_real[C])(handle, info);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  if (!info || !sample_for(handle, &pad, &sequence, &feed))
    return rc;
  __atomic_fetch_add(&s_ctl->info_answers, 1, __ATOMIC_RELAXED);
  return AnswerControllerInfo(rc, static_cast<uint8_t *>(info), pad.count,
                              C == kExtInfo);
}

/* A DualShock 4 has no adaptive triggers: what libScePad refuses for it is
   reported as triggers at rest (8 bytes) and as an effect accepted. */
int32_t hook_trigger_state(int32_t handle, void *state) {
  using Fn = int32_t (*)(int32_t, void *);
  const int32_t rc = reinterpret_cast<Fn>(s_real[kTriggerState])(handle, state);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  if (rc == 0 || !state || !sample_for(handle, &pad, &sequence, &feed))
    return rc;
  memset(state, 0, 8);
  return 0;
}

int32_t hook_set_trigger(int32_t handle, const void *effect) {
  using Fn = int32_t (*)(int32_t, const void *);
  const int32_t rc = reinterpret_cast<Fn>(s_real[kSetTrigger])(handle, effect);
  PadData pad;
  uint32_t sequence;
  Feed *feed;
  return rc != 0 && sample_for(handle, &pad, &sequence, &feed) ? 0 : rc;
}

bool resolve() {
  uint32_t pad = 0;
  if (kernel_dynlib_handle(getpid(), "libScePad.sprx", &pad) != 0)
    return false;
  for (uint32_t c = 0; c < kCallCount; ++c) {
    intptr_t a = kernel_dynlib_dlsym(getpid(), pad, kCalls[c].name);
    if (a <= 0)
      a = kernel_dynlib_resolve(getpid(), pad, kCalls[c].nid);
    s_real[c] = a > 0 ? uint64_t(a) : 0;
  }
  intptr_t get = kernel_dynlib_dlsym(getpid(), pad, "scePadGetHandle");
  if (get <= 0)
    get = kernel_dynlib_resolve(getpid(), pad, "u1GRHp+oWoY");
  s_get_handle = get > 0 ? reinterpret_cast<decltype(s_get_handle)>(get) : nullptr;
  s_hook[kReadState] = reinterpret_cast<uint64_t>(&hook_state<kReadState>);
  s_hook[kRead] = reinterpret_cast<uint64_t>(&hook_queue<kRead>);
  s_hook[kReadStateExt] = reinterpret_cast<uint64_t>(&hook_state<kReadStateExt>);
  s_hook[kReadExt] = reinterpret_cast<uint64_t>(&hook_queue<kReadExt>);
  s_hook[kDataInternal] = reinterpret_cast<uint64_t>(&hook_state<kDataInternal>);
  s_hook[kInfo] = reinterpret_cast<uint64_t>(&hook_info<kInfo>);
  s_hook[kExtInfo] = reinterpret_cast<uint64_t>(&hook_info<kExtInfo>);
  s_hook[kTriggerState] = reinterpret_cast<uint64_t>(&hook_trigger_state);
  s_hook[kSetTrigger] = reinterpret_cast<uint64_t>(&hook_set_trigger);
  Log("libScePad: ReadState 0x%lx Read 0x%lx GetControllerInformation 0x%lx "
      "GetHandle %p",
      (unsigned long)s_real[kReadState], (unsigned long)s_real[kRead],
      (unsigned long)s_real[kInfo], reinterpret_cast<void *>(s_get_handle));
  return s_get_handle && (s_real[kReadState] || s_real[kRead]);
}

/* ---- import slots (the service thread only) ----------------------------- */

struct Slot {
  uint64_t *address;
  uint32_t call;
};
constexpr uint32_t kMaxSlots = 64;
Slot s_slots[kMaxSlots];
uint32_t s_slot_count;
size_t s_scanned_modules; /* module count at the last scan */

/* Points the import slots of one segment that hold a libScePad call we
   answer at our hook for it. */
bool hook_segment(const ModuleSegment &seg, const char *module) {
  uint32_t prot = 0;
  if (!Readable(seg.address, seg.size, &prot))
    return true;
  auto *words = reinterpret_cast<uint64_t *>(seg.address);
  for (uint32_t w = 0; w < seg.size / 8; ++w) {
    const uint64_t value = words[w];
    for (uint32_t c = 0; c < kCallCount; ++c) {
      if (!s_real[c] || value != s_real[c])
        continue;
      if (s_slot_count >= kMaxSlots) {
        Log("more than %u pad import slots; the rest stay libScePad's",
            kMaxSlots);
        return false;
      }
      uint64_t *slot = &words[w];
      SwapSlot(slot, s_real[c], s_hook[c]);
      if (__atomic_load_n(slot, __ATOMIC_ACQUIRE) != s_hook[c])
        break; /* its page would not open */
      s_slots[s_slot_count++] = {slot, c};
      Log("%s: %s slot %p hooked", module, kCalls[c].name,
          static_cast<void *>(slot));
      break;
    }
  }
  return true;
}

/* Hooks what is not hooked yet; cheap when no module came or went. */
void hook_imports() {
  int32_t handles[kMaxModules];
  const size_t count = ListModules(handles);
  if (count == s_scanned_modules)
    return;
  s_scanned_modules = count;
  ForEachGameSegment(handles, count, hook_segment);
  __atomic_store_n(&s_ctl->hook_count, s_slot_count, __ATOMIC_RELEASE);
}

/* Every slot that still holds our hook gets libScePad's function back; one
   the KB+M agent took since is its own (it stops calling us, see below). */
void restore_imports() {
  for (uint32_t i = 0; i < s_slot_count; ++i)
    SwapSlot(s_slots[i].address, s_hook[s_slots[i].call],
             s_real[s_slots[i].call]);
  Log("%u import slot(s) restored", s_slot_count);
  s_slot_count = 0;
  s_scanned_modules = 0;
  __atomic_store_n(&s_ctl->hook_count, 0u, __ATOMIC_RELEASE);
}

/* The KB+M agent hooks the same four reads. Whichever of us came first, it
   is told to call our hooks in place of libScePad's (its control page's
   lower_layer), so the game's read goes KB+M -> us -> libScePad; off, it
   calls libScePad again within its next service round. */
void layer_under_kbm(bool on) {
  namespace kbm = onion::kbm;
  const uint64_t page = FindPage(sizeof(kbm::ControlPage), [](uint64_t start) {
    const auto *p = reinterpret_cast<const kbm::ControlPage *>(start);
    return p->magic == kbm::kControlMagic &&
           p->layout_version == kbm::kControlLayoutVersion;
  });
  if (page) {
    __atomic_store_n(&reinterpret_cast<kbm::ControlPage *>(page)->lower_layer,
                     on ? reinterpret_cast<uint64_t>(s_ctl->read_hooks) : 0,
                     __ATOMIC_RELEASE);
    Log("KB+M agent %s", on ? "now reads through us" : "reads libScePad again");
  }
}

/* ---- receiver ----------------------------------------------------------- */

int s_socket = -1;
pthread_t s_receiver;
std::atomic<bool> s_receiver_stop{false};

/* 127.0.0.1:kPort; a read gives up after 250 ms so the thread can be
   stopped. -1 with errno in the control page when the port is not ours. */
int open_socket() {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) {
    __atomic_store_n(&s_ctl->last_error, errno, __ATOMIC_RELAXED);
    return -1;
  }
  sockaddr_in address{};
  address.sin_len = sizeof(address);
  address.sin_family = AF_INET;
  address.sin_port = htons(kPort);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const timeval timeout{0, 250000};
  if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
      setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0) {
    __atomic_store_n(&s_ctl->last_error, errno, __ATOMIC_RELAXED);
    close(fd);
    return -1;
  }
  __atomic_store_n(&s_ctl->last_error, 0, __ATOMIC_RELAXED);
  return fd;
}

void store(const Packet &packet) {
  const uint64_t now = NowUs();
  Feed *feed = nullptr, *spare = nullptr;
  for (Feed &f : s_feeds) {
    const int32_t user = f.user.load(std::memory_order_relaxed);
    if (user == packet.user_id) {
      feed = &f;
      break;
    }
    /* free, or its user has not been sent for a while */
    if (!spare && (user < 0 || now - f.received_us > 4 * kSampleLifeUs))
      spare = &f;
  }
  if (!feed) {
    if (!spare)
      return;
    feed = spare;
    feed->handle.store(-1, std::memory_order_release);
    feed->delivered.store(0, std::memory_order_relaxed);
    feed->user.store(packet.user_id, std::memory_order_release);
  }
  feed->lock.fetch_add(1, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  feed->pad = packet.pad;
  feed->sequence = packet.sequence;
  feed->received_us = now;
  feed->lock.fetch_add(1, std::memory_order_release);
  __atomic_store_n(&s_ctl->user_id, packet.user_id, __ATOMIC_RELAXED);
  __atomic_fetch_add(&s_ctl->packets, 1, __ATOMIC_RELAXED);
}

void *receiver(void *) {
  uint8_t data[sizeof(Packet) + 8]; /* longer datagrams are not ours */
  while (!s_receiver_stop.load(std::memory_order_acquire)) {
    if (s_socket < 0) { /* lost (below): try for it again once a second */
      for (int i = 0; i < 4 && !s_receiver_stop.load(); ++i)
        usleep(250000);
      s_socket = open_socket();
      continue;
    }
    const ssize_t n = recvfrom(s_socket, data, sizeof(data), 0, nullptr, nullptr);
    if (n < 0) {
      if (errno == EAGAIN || errno == EINTR)
        continue;
      /* the socket did not survive (rest mode, network reset): a new one */
      __atomic_store_n(&s_ctl->last_error, errno, __ATOMIC_RELAXED);
      close(s_socket);
      s_socket = -1;
      continue;
    }
    if (!ValidPacket(data, static_cast<size_t>(n)))
      continue;
    Packet packet;
    memcpy(&packet, data, sizeof(packet));
    store(packet);
  }
  return nullptr;
}

/* ---- service (the agent's main thread) ---------------------------------- */

/* Each sent user's pad handle in this game, asked from libScePad the public
   way; it changes when the game opens the pad or opens it again. */
void resolve_handles() {
  for (Feed &f : s_feeds) {
    const int32_t user = f.user.load(std::memory_order_acquire);
    if (user < 0)
      continue;
    int32_t handle = s_get_handle(user, 0, 0);
    if (handle <= 0)
      handle = -1;
    if (f.user.load(std::memory_order_acquire) != user)
      continue; /* the receiver gave the feed to another user meanwhile */
    if (f.handle.exchange(handle, std::memory_order_acq_rel) != handle) {
      __atomic_store_n(&s_ctl->handle, handle, __ATOMIC_RELAXED);
      Log("user 0x%x: pad handle 0x%x", user, handle);
    }
  }
}

bool start() {
  static int logged_error; /* one line per reason, not four a second */
  s_socket = open_socket();
  if (s_socket < 0) {
    if (s_ctl->last_error != logged_error)
      Log("port %u not ours (errno %d); trying again", kPort,
          static_cast<int>(s_ctl->last_error));
    logged_error = s_ctl->last_error;
    return false;
  }
  logged_error = 0;
  s_receiver_stop.store(false, std::memory_order_release);
  if (pthread_create(&s_receiver, nullptr, receiver, nullptr) != 0) {
    Log("receiver thread not created");
    close(s_socket);
    s_socket = -1;
    return false;
  }
  hook_imports();
  s_bridging.store(true, std::memory_order_release);
  __atomic_or_fetch(&s_ctl->status, kStatusBridging, __ATOMIC_RELEASE);
  layer_under_kbm(true);
  Log("bridging: %u import slot(s), port %u", s_slot_count, kPort);
  return true;
}

void stop() {
  s_bridging.store(false, std::memory_order_release); /* hooks pass through */
  __atomic_and_fetch(&s_ctl->status, ~kStatusBridging, __ATOMIC_RELEASE);
  layer_under_kbm(false);
  restore_imports();
  s_receiver_stop.store(true, std::memory_order_release);
  pthread_join(s_receiver, nullptr);
  if (s_socket >= 0)
    close(s_socket);
  s_socket = -1;
  for (Feed &f : s_feeds) {
    f.handle.store(-1, std::memory_order_release);
    f.user.store(-1, std::memory_order_release);
  }
  Log("stopped");
}

bool map_control() {
  void *p = mmap(reinterpret_cast<void *>(kControlHint), kControlBytes,
                 PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
  if (p == MAP_FAILED)
    return false;
  s_ctl = static_cast<ControlPage *>(p); /* anonymous memory comes zeroed */
  s_ctl->layout = kControlLayout;
  s_ctl->page_size = static_cast<uint32_t>(kControlBytes);
  s_ctl->user_id = -1;
  s_ctl->handle = -1;
  for (int k = 0; k < kLayerReads; ++k)
    s_ctl->read_hooks[k] = s_hook[k];
  /* last: the daemon never finds half a page */
  __atomic_store_n(&s_ctl->magic, kControlMagic, __ATOMIC_RELEASE);
  return true;
}

[[noreturn]] void Park() {
  for (;;)
    sleep(3600);
}

} // namespace

int main() {
  uint32_t kernel = 0;
  if (kernel_dynlib_handle(getpid(), "libkernel.sprx", &kernel) != 0)
    kernel_dynlib_handle(getpid(), "libkernel_sys.sprx", &kernel);
  const intptr_t out = kernel_dynlib_dlsym(getpid(), kernel, "sceKernelDebugOutText");
  s_out = out > 0 ? reinterpret_cast<decltype(s_out)>(out) : nullptr;
  Log("agent in pid %d", getpid());

  /* the daemon injects once libScePad is in; retry a little in case it is
     not yet, then leave the game alone */
  for (int tries = 0; !resolve(); sleep(1)) {
    if (++tries >= 30) {
      Log("libScePad's calls not found after %d tries; the game is left alone",
          tries);
      Park();
    }
  }
  if (!map_control()) {
    Log("control page not mapped; the game is left alone");
    Park();
  }
  Log("control page at %p; waiting for the daemon's switch",
      static_cast<void *>(s_ctl));

  /* the daemon's switch is followed within a quarter second; while on, the
     handles are kept current and modules loaded later get hooked */
  bool bridging = false;
  for (uint32_t round = 0;; ++round) {
    const uint32_t wanted = __atomic_load_n(&s_ctl->wanted, __ATOMIC_ACQUIRE);
    if (wanted == kSwitchOn && !bridging)
      bridging = start();
    else if (wanted != kSwitchOn && bridging) {
      stop();
      bridging = false;
    }
    if (wanted == kSwitchRetire) {
      __atomic_store_n(&s_ctl->magic, 0ull, __ATOMIC_RELEASE);
      Log("retired: a newer agent takes over");
      Park();
    }
    if (bridging) {
      resolve_handles();
      if (round % 12 == 0)
        hook_imports();
    }
    usleep(250000);
  }
}
