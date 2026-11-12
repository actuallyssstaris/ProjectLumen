/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * DualShock 4 in PS5 games: what its three parts share.
 *
 *   ShellUI (source)   reads each signed-in user's DualShock 4 through the
 *                      system's own libScePad and sends every sample to the
 *                      game as one datagram on the loopback interface;
 *   ds4_agent (game)   answers the game's pad calls for that user's handle
 *                      with those samples;
 *   daemon             puts the agent into each game and switches it.
 *
 * The sample rules, the controller-information answer and the queued-read
 * rule in this file are ported from PoorDS4 0.2.0
 * (https://github.com/ItsBlurf/PoorDS4, commit aa568a5, by ItsBlurf,
 * GPL-3.0-or-later; payload/game_pad_bridge_main.c and
 * payload/wireless_ds4.c), which builds on Ghostcontrol by StonedModder
 * (https://github.com/StonedModder/Ghostcontrol-PS5-USB-Controller-Patcher).
 * PoorDS4's source files carry the notice "SPDX-License-Identifier:
 * GPL-3.0-or-later" and name no copyright holder beyond its NOTICE.md.
 *
 * Header only, no heap, no libc beyond memcpy/memset: it compiles into the
 * agent, ShellUI, the daemon and the host tests alike.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace onion::ds4 {

/* ---- ScePadData, as libScePad fills it for every controller ------------- */

struct PadTouch {
  uint16_t x, y;
  uint8_t finger; /* bit 7: not touching */
  uint8_t reserved[3];
};
struct PadData {
  uint32_t buttons;
  uint8_t lx, ly, rx, ry;
  uint8_t l2, r2;
  uint16_t reserved0;
  float quat[4];
  float velocity[3];
  float acceleration[3];
  uint8_t fingers;
  uint8_t touch_reserved[7];
  PadTouch touch[2];
  uint8_t connected;
  uint8_t reserved1[3];
  uint64_t timestamp;
  uint8_t extension[16];
  uint8_t count; /* the connection's number: +1 at every reconnect */
  uint8_t reserved2[15];
};
static_assert(sizeof(PadData) == 0x78, "ScePadData");
static_assert(offsetof(PadData, connected) == 0x4c, "ScePadData.connected");
static_assert(offsetof(PadData, count) == 0x68, "ScePadData.count");

/* Set by libScePad while the system has the controller (PS button, Control
   Center): the game then gets no buttons. */
constexpr uint32_t kPadIntercepted = 0x80000000u;
constexpr int kMaxPads = 4; /* the console signs in four users at most */

/* ---- which controller is it (scePadGetDeviceInfo: vendor, product) ------ */

constexpr uint16_t kSonyVendor = 0x054c;

constexpr bool IsDualShock4(uint16_t vendor, uint16_t product) {
  return vendor == kSonyVendor &&
         (product == 0x05c4 || product == 0x09cc || product == 0x0ba0);
}

constexpr bool IsDualSense(uint16_t vendor, uint16_t product) {
  return vendor == kSonyVendor && (product == 0x0ce6 || product == 0x0df2);
}

/* ---- source side: a DualShock 4 sample as a PS5 game expects it --------- */

/* The DualShock 4 touch pad is 1920x942; games are told 1920x1080 (see
   AnswerControllerInfo), so y is stretched to match. With no finger down
   both touches carry the "not touching" bit. A stick resting within 12 of
   the centre reads as centred: worn DualShock 4 sticks drift in menus. */
inline void NormalizeSample(PadData *pad) {
  if (pad->fingers == 0) {
    pad->touch[0].finger |= 0x80;
    pad->touch[1].finger |= 0x80;
  } else {
    for (PadTouch &touch : pad->touch) {
      if ((touch.finger & 0x80) || touch.y >= 942)
        continue;
      const uint32_t y = (touch.y * 1080u + 471u) / 942u;
      touch.y = static_cast<uint16_t>(y > 1079u ? 1079u : y);
    }
  }
  uint8_t *const axes[4] = {&pad->lx, &pad->ly, &pad->rx, &pad->ry};
  for (uint8_t *axis : axes)
    if (*axis >= 116 && *axis <= 140)
      *axis = 128;
}

/* Nothing held, still connected: the same connection number and time as
   `last`, so the game sees neither a new controller nor time going back. */
inline void NeutralSample(PadData *pad, const PadData &last) {
  memset(pad, 0, sizeof(*pad));
  pad->lx = pad->ly = pad->rx = pad->ry = 128;
  pad->quat[3] = 1.0f;
  pad->connected = 1;
  pad->touch[0].finger = pad->touch[1].finger = 0x80;
  pad->count = last.count;
  pad->timestamp = last.timestamp;
}

/* A controller that drops out (Bluetooth hiccup, a moment out of range) is
   shown to the game as connected with nothing held for this long; only then
   does the game see it gone and ask for a controller. */
constexpr uint64_t kDropGraceMs = 2500;

enum class Feed : uint8_t {
  Sample,  /* send what was read */
  Neutral, /* send NeutralSample */
  None,    /* send nothing: the game falls back to its own (disconnected) pad */
};

/* `dropped_at_ms` is the caller's per-controller state, 0 while connected. */
inline Feed FeedFor(bool connected, uint64_t now_ms, uint64_t *dropped_at_ms) {
  if (connected) {
    *dropped_at_ms = 0;
    return Feed::Sample;
  }
  if (*dropped_at_ms == 0)
    *dropped_at_ms = now_ms ? now_ms : 1; /* 0 means "connected" */
  return now_ms < *dropped_at_ms || now_ms - *dropped_at_ms < kDropGraceMs
             ? Feed::Neutral
             : Feed::None;
}

/* ---- the wire: one datagram per sample, ShellUI -> agent ---------------- */

constexpr uint16_t kPort = 24454; /* UDP, 127.0.0.1 only */
constexpr uint32_t kPacketMagic = 0x50345344u; /* "DS4P" */
constexpr uint16_t kPacketVersion = 1;

struct Packet {
  uint32_t magic;
  uint16_t version;
  uint16_t size;     /* sizeof(Packet) */
  int32_t user_id;   /* whose controller */
  uint32_t sequence; /* +1 per sample of this user, never 0 */
  PadData pad;       /* already normalized */
};
static_assert(sizeof(Packet) == 16 + sizeof(PadData), "Packet");

inline bool ValidPacket(const void *data, size_t length) {
  Packet head;
  if (length != sizeof(Packet))
    return false;
  memcpy(&head, data, sizeof(head));
  return head.magic == kPacketMagic && head.version == kPacketVersion &&
         head.size == sizeof(Packet) && head.user_id >= 0 && head.sequence != 0;
}

/* The agent uses a sample this long after it arrived; the source sends one
   every few milliseconds, so older means the source is gone. */
constexpr uint64_t kSampleLifeUs = 500000;

/* ---- agent side: what a hooked pad call gives the game ------------------ */

inline uint32_t ButtonsOf(const void *sample) {
  uint32_t buttons;
  memcpy(&buttons, sample, sizeof(buttons));
  return buttons;
}

/* scePadReadState, scePadReadStateExt, scePadGetDataInternal: `out` holds
   what libScePad wrote and `native` what it returned. The system keeping the
   controller wins; otherwise the DualShock 4 sample replaces the record of
   the "disconnected" pad. Returns the result for the game. */
inline int32_t AnswerState(int32_t native, void *out, const PadData &sample,
                           bool *translated) {
  *translated = false;
  if (native == 0 && (ButtonsOf(out) & kPadIntercepted))
    return native;
  memcpy(out, &sample, sizeof(sample));
  *translated = true;
  return 0;
}

/* scePadRead, scePadReadExt (the queue of samples since the last call): one
   new sample when the source has published since this handle last read,
   none otherwise. Even then the latest sample is left in out[0]: titles
   that look at out[0].connected after an empty read must not find the
   disconnected record libScePad put there. `delivered` is the handle's
   state: the sequence it last got. */
inline int32_t AnswerQueue(int32_t native, void *out, const PadData &sample,
                           uint32_t sequence, uint32_t *delivered,
                           bool *translated) {
  *translated = false;
  if (native > 0 && (ButtonsOf(out) & kPadIntercepted))
    return native;
  memcpy(out, &sample, sizeof(sample));
  if (sequence == *delivered)
    return 0;
  *delivered = sequence;
  *translated = true;
  return 1;
}

/* scePadGetControllerInformation / scePadGetExtControllerInformation for a
   bridged handle: a connected standard controller.
     +0x00 float    touch pad density      +0x0a u8  connection type
     +0x04 u16,u16  touch pad resolution   +0x0b u8  connection number
     +0x08 u8,u8    stick dead zones       +0x0c i32 connected
     +0x10 i32      device class           +0x14 u8[8] reserved
   What libScePad answered is kept when it is usable; a failed call or the
   DualShock 4's own 942-line touch pad becomes 1920x1080 at density 1.0
   with dead zones of 13 (NormalizeSample stretches y to match). The
   extended form gets its type byte (+0x1c) and a cleared tail (to +0x30)
   only when libScePad's call failed. */
constexpr size_t kControllerInfoSize = 28, kExtControllerInfoSize = 48;

inline int32_t AnswerControllerInfo(int32_t native, uint8_t *info,
                                    uint8_t connection_number, bool extended) {
  uint16_t width, height;
  memcpy(&width, info + 4, sizeof(width));
  memcpy(&height, info + 6, sizeof(height));
  if (native != 0 || width == 0 || width > 8192 || height == 0 ||
      height > 8192 || height == 942) {
    const float density = 1.0f;
    const uint16_t size[2] = {1920, 1080};
    memcpy(info, &density, sizeof(density));
    memcpy(info + 4, size, sizeof(size));
    info[8] = info[9] = 13;
    memset(info + 20, 0, 8);
  }
  info[10] = 1; /* as a DualSense reports itself */
  info[11] = connection_number;
  const int32_t state[2] = {1 /* connected */, 0 /* standard controller */};
  memcpy(info + 12, state, sizeof(state));
  if (extended && native != 0) {
    info[28] = 1;
    memset(info + 29, 0, kExtControllerInfoSize - 29);
  }
  return 0;
}

/* ---- the agent's control page (inside the game) ------------------------- */

/* The agent maps kControlBytes (read-write, anonymous) at kControlHint when
   the game has room there, anywhere otherwise (the hint is never forced
   over anything), and writes the magic last; the daemon looks at the hint,
   then through the game's mappings of that size, for the magic. The first
   five fields never move, so any daemon can switch off and retire any
   agent. */
constexpr uint64_t kControlHint = 0x3e0000000ull;
constexpr size_t kControlBytes = 0x10000;
constexpr uint64_t kControlMagic = 0x3147444252345344ull; /* "DS4RBDG1" */
constexpr uint32_t kControlLayout = 1;

enum Switch : uint32_t {
  kSwitchOff = 0,    /* slots restored, socket closed, receiver stopped */
  kSwitchOn = 1,
  kSwitchRetire = 2, /* as off, then the page gives up its magic: a newer
                        agent is about to replace this one */
};
enum Status : uint32_t {
  kStatusBridging = 1u << 0, /* hooks in, receiver listening */
};

/* The four reads the KB+M agent hooks as well, in its order. */
constexpr int kLayerReads = 4;

struct ControlPage {
  uint64_t magic;
  uint32_t layout;
  uint32_t page_size;
  volatile uint32_t wanted; /* Switch, written by the daemon */
  /* --- from here the layout may change with kControlLayout --- */
  volatile uint32_t status; /* Status bits */
  uint32_t agent_build;     /* a checksum of the agent ELF, written by the
                               daemon after it injects */
  volatile uint32_t hook_count; /* import slots now pointing at the agent */
  volatile int32_t last_error;  /* errno of the last socket failure, 0 none */
  volatile int32_t user_id;     /* the last DualShock 4 user heard of, -1 */
  volatile int32_t handle;      /* that user's pad handle in the game, -1 */
  uint32_t reserved0;
  volatile uint64_t packets;     /* samples received */
  volatile uint64_t translated;  /* pad reads answered with a sample */
  volatile uint64_t intercepted; /* ... left to the system instead */
  volatile uint64_t info_answers; /* controller-information calls answered */
  /* Our hooks for scePadReadState, scePadRead, scePadReadStateExt and
     scePadReadExt: the KB+M agent calls these in place of libScePad's, so
     both work in one game whichever came first. */
  uint64_t read_hooks[kLayerReads];
};
static_assert(sizeof(ControlPage) <= kControlBytes, "ControlPage fits its page");

} // namespace onion::ds4
