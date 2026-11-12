/* Copyright (C) 2026 OnionHEN / LightningMods
 *
 * The daemon's side of an agent it injects into a game (kbm_agent,
 * ds4_agent): the game's memory, its loaded libraries, the agent's control
 * page and which build of the agent is running.
 */
#pragma once

#include <onion/proc_dmap.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>

namespace onion::daemon::game_agent {

inline bool sprx_loaded(pid_t pid, const char *name) {
  uint32_t handle = static_cast<uint32_t>(-1);
  return kernel_dynlib_handle(pid, name, &handle) == 0 &&
         handle != static_cast<uint32_t>(-1);
}

/* mdbg faults in pages the agent has not touched yet; the DMAP route is the
   fallback where mdbg is refused. */
inline bool game_read(pid_t pid, uint64_t addr, void *buf, size_t len) {
  return mdbg_copyout(pid, static_cast<intptr_t>(addr), buf, len) == 0 ||
         onion_proc_copyout(pid, addr, buf, len) == 0;
}

inline bool game_write(pid_t pid, uint64_t addr, const void *buf, size_t len) {
  return mdbg_copyin(pid, buf, static_cast<intptr_t>(addr), len) == 0 ||
         onion_proc_copyin(pid, addr, buf, len) == 0;
}

/* An agent's control page in the game: the read-write anonymous mapping of
   at least `size` bytes whose first bytes, read as a Head, satisfy `match`
   (the agent picks the address and starts the page with its magic). */
template <typename Head, typename Match>
uint64_t find_page(pid_t pid, size_t size, Match match) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, static_cast<int>(pid)};
  size_t bytes = 0;
  if (sysctl(mib, 4, nullptr, &bytes, nullptr, 0) != 0 || !bytes)
    return 0;
  bytes += 16 * 1024;
  std::unique_ptr<char[]> buf(new (std::nothrow) char[bytes]);
  if (!buf || sysctl(mib, 4, buf.get(), &bytes, nullptr, 0) != 0)
    return 0;
  for (char *p = buf.get(); p < buf.get() + bytes;) {
    const auto *e = reinterpret_cast<const kinfo_vmentry *>(p);
    if (e->kve_structsize <= 0)
      break;
    p += e->kve_structsize;
    if ((e->kve_protection & 3) != 3 || (e->kve_protection & 4) ||
        e->kve_end - e->kve_start < size)
      continue;
    Head head{};
    if (game_read(pid, e->kve_start, &head, sizeof(head)) && match(head))
      return e->kve_start;
  }
  return 0;
}

/* Which agent build runs: a checksum (FNV-1a, never 0) of the ELF we inject. */
inline uint32_t elf_checksum(const uint8_t *elf, int size) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < size; ++i)
    h = (h ^ elf[i]) * 16777619u;
  return h ? h : 1u;
}

} // namespace onion::daemon::game_agent
