/* What the agents that run inside a game share (kbm_agent, ds4_agent): the
 * game's own modules, their import slots, and finding an agent's page.
 *
 * Everything is found at run time through libkernel and the kernel's list
 * of the process's mappings; nothing here depends on a firmware version.
 * Header only: each agent is one small ELF.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>

#include <ps5/kernel.h>

extern "C" {
int sceKernelGetModuleList(int32_t *handles, size_t max, size_t *count);
int sceKernelQueryMemoryProtection(void *address, void **start, void **end,
                                   uint32_t *prot);
}

namespace onion::game_agent {

/* libkernel's description of a loaded module (sceKernelGetModuleInfo). */
struct ModuleSegment {
  uint64_t address;
  uint32_t size;
  int32_t prot;
};
struct ModuleInfo {
  uint64_t size;
  char name[256];
  ModuleSegment segments[4];
  uint32_t segment_count;
  uint8_t fingerprint[20];
};
static_assert(sizeof(ModuleInfo) == 0x160, "SceKernelModuleInfo");
extern "C" int sceKernelGetModuleInfo(int32_t handle, ModuleInfo *info);

constexpr size_t kPageSize = 0x4000;
constexpr size_t kMaxModules = 256;

/* The protection of the mapping at `address` now, and where it ends. */
inline bool Mapped(uint64_t address, uint32_t *prot, uint64_t *end = nullptr) {
  void *first = nullptr, *last = nullptr;
  if (sceKernelQueryMemoryProtection(reinterpret_cast<void *>(address), &first,
                                     &last, prot) != 0)
    return false;
  if (end)
    *end = reinterpret_cast<uint64_t>(last);
  return true;
}

/* Readable for `length` bytes from `address`, by the kernel's account. */
inline bool Readable(uint64_t address, size_t length, uint32_t *prot) {
  uint64_t end = 0;
  return Mapped(address, prot, &end) && (*prot & PROT_READ) &&
         address + length <= end;
}

/* Runs `write` on the slot, its page opened just for that when `prot` (the
   protection now) says read-only. false: the page stayed shut, nothing ran. */
template <typename Write>
bool WriteSlot(uint64_t slot, uint32_t prot, Write write) {
  const uint64_t page = slot & ~uint64_t(kPageSize - 1);
  const bool was_writable = prot & PROT_WRITE;
  if (!was_writable && kernel_mprotect(getpid(), page, kPageSize,
                                       PROT_READ | PROT_WRITE) != 0)
    return false;
  write();
  if (!was_writable)
    kernel_mprotect(getpid(), page, kPageSize, prot);
  return true;
}

/* Puts `to` in a slot that still holds `from`. A slot whose page has gone (its
   module unloaded) is left alone. */
inline void SwapSlot(uint64_t *slot, uint64_t from, uint64_t to) {
  const uint64_t address = reinterpret_cast<uint64_t>(slot);
  uint32_t prot = 0;
  if (!Mapped(address, &prot))
    return;
  /* a failed swap writes too, and the page may be read-only */
  WriteSlot(address, prot, [slot, from, to] {
    uint64_t expected = from;
    __atomic_compare_exchange_n(slot, &expected, to, false, __ATOMIC_ACQ_REL,
                                __ATOMIC_RELAXED);
  });
}

/* Shipped with the system (.sprx, from /system/common/lib); a game's own modules
   are eboot.bin and .prx files from /app0/sce_module. */
inline bool SystemModule(const char *name) {
  const size_t n = strnlen(name, 256);
  return n >= 5 && memcmp(name + n - 5, ".sprx", 5) == 0;
}

inline bool GetModuleInfo(int32_t handle, ModuleInfo *info) {
  memset(info, 0, sizeof(*info));
  info->size = sizeof(*info);
  return sceKernelGetModuleInfo(handle, info) == 0;
}

/* The handles of the loaded modules (room for kMaxModules); when the list is
   refused, the low handle numbers that answer stand in for it. */
inline size_t ListModules(int32_t *handles) {
  size_t count = 0;
  if (sceKernelGetModuleList(handles, kMaxModules, &count) == 0 &&
      count <= kMaxModules)
    return count;
  count = 0;
  for (int32_t handle = 0; handle < int32_t(kMaxModules); ++handle) {
    ModuleInfo info;
    if (GetModuleInfo(handle, &info))
      handles[count++] = handle;
  }
  return count;
}

/* Calls visit(segment, module name) for the data segments of the game's own
   modules among `handles`, until it returns false. */
template <typename Visit>
void ForEachGameSegment(const int32_t *handles, size_t count, Visit visit) {
  for (size_t h = 0; h < count; ++h) {
    ModuleInfo info;
    if (!GetModuleInfo(handles[h], &info) || SystemModule(info.name))
      continue;
    const uint32_t segments = info.segment_count < 4 ? info.segment_count : 4;
    for (uint32_t s = 0; s < segments; ++s) {
      const ModuleSegment &seg = info.segments[s];
      /* code is execute-only: reading it faults */
      if ((seg.prot & PROT_EXEC) || !(seg.prot & PROT_READ))
        continue;
      if (!visit(seg, info.name))
        return;
    }
  }
}

/* The first read-write, non-executable mapping of at least `size` readable
   bytes for which match(start) is true, else 0: how an agent finds a page
   another agent mapped in this process (each starts with its own magic). */
template <typename Match> uint64_t FindPage(size_t size, Match match) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, getpid()};
  size_t bytes = 0;
  if (sysctl(mib, 4, nullptr, &bytes, nullptr, 0) != 0 || !bytes)
    return 0;
  bytes += 16 * 1024;
  const size_t buf_size = bytes; /* sysctl lowers `bytes` to what it wrote */
  void *buf = mmap(nullptr, buf_size, PROT_READ | PROT_WRITE,
                   MAP_ANON | MAP_PRIVATE, -1, 0);
  if (buf == MAP_FAILED)
    return 0;
  uint64_t found = 0;
  if (sysctl(mib, 4, buf, &bytes, nullptr, 0) == 0) {
    for (char *p = static_cast<char *>(buf);
         p < static_cast<char *>(buf) + bytes;) {
      const auto *e = reinterpret_cast<const kinfo_vmentry *>(p);
      if (e->kve_structsize <= 0)
        break;
      p += e->kve_structsize;
      const uint64_t start = e->kve_start;
      uint32_t prot = 0;
      if ((e->kve_protection & 3) != 3 || (e->kve_protection & 4) ||
          e->kve_end - start < size || !Readable(start, size, &prot))
        continue;
      if (match(start)) {
        found = start;
        break;
      }
    }
  }
  munmap(buf, buf_size);
  return found;
}

} // namespace onion::game_agent
