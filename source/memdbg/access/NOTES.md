# access/ notes

Files: `access.hpp` (the factory), `access_ps5.cpp` (console),
`access_logic.hpp` (header-only pure logic, shared by the console file and `tests/test_access_logic.cpp`).

To link `access_ps5.cpp` util needs `onion_proc` (`proc_dmap.cpp`), include path
`source/libonion_proc/include`, and `libkernel_sys` (`sceKernelGetAppInfo`). Nothing else from the
project. Nothing was added to `libonion_proc`: the cached table walk lives here (`PageWalker`), the
cheats and the FPS sampler keep their functions untouched.

## Measured on the console (PS5 Slim, 11.40, game CUSA14909, 2026-11-12)

- `sysctl kern.proc.vmmap.<pid>` works for another pid; `kve_path` is always empty.
- Kernel `vm_map_entry` on 11.40 and 13.42: prev 0x00, next 0x08, start 0x20, end 0x28 (as FreeBSD),
  **protection 0x64, name 0x150** (not 0x5C / 0x8D of `freebsd-helper.h`), 0x178 bytes per entry.
  Since 2026-11-12 nothing of this is a firmware table: `kernel_map()` finds it at run time, once per
  run of util (`detect_map_entry_layout()`, `map_entry_size()`), from the first process whose entries allow it:
  1. entry size = the smallest distance between two entry addresses (one kernel zone; at most 0x400),
     so the detection never reads past an entry;
  2. protection = the only offset whose low 3 bits equal the sysctl protection on every entry both maps
     have (at least 8 shared, half of all, two or more different protections);
  3. name = offsets where every entry holds a printable NUL-terminated string or starts with NUL, with 8+
     distinct strings of 2+ characters; a string read one byte late is still one, so the field is the
     lowest such offset and every other one must lie within its 32 bytes.
  No unique answer = no kernel names for that call (tried again on the next one), never wrong ones.
  Captures behind it: `tests/fixtures/`. SceShellUI never passes step 2 (one entry
  disagrees with the sysctl, see below), so it neither gives the layout nor gets kernel names.
  As before, the names are used only when `names_agree` holds for the process.
- The walk follows only pointers in the kernel half, 8-byte aligned, and at most 16384 entries.
- `sceKernelGetAppInfo` gives the title id for any pid from the payload.
- **Where a read's time went** (over 1 MiB = 256 pages):
  - the table walk: 5.3 ms with one `onion_proc_translate` per page (4 kernel reads each, ~21 us a
    page), 0.03 ms with whole table pages kept (`PageWalker`);
  - the copy, ordinary memory (libraries, heaps of the system allocator; page-table flags `0xc67`):
    1.4 ms page by page, 0.19 ms as physically contiguous runs = about 5 GB/s;
  - the copy, the game's **direct memory** (flags `0x067`, and `0x0f7` for graphics memory):
    24 ms per MiB = **about 42 MB/s however it is cut**. The kernel's direct map of that memory is
    not cached; the game's own mapping is. That, not the walk, was the 44 MB/s of the first measurement.
  - the same direct memory through the mdbg syscall: 4 MiB in 8.9 ms = about 450 MB/s (graphics
    memory 120 MB/s), with a fixed cost of about 0.2 ms per call (the SDK switches the caller's
    authid and caps around it).
- So `read()` on firmware >= 8.40 now: plans the whole range first with the cached walk (a missing
  page fails the read before anything is copied), copies one page through the direct map and times
  it; if that page was slow (`copy_is_slow`, under 250 MB/s) and the read is 16 KiB or more, the
  rest goes through mdbg, else through the direct map run by run (runs of at most 64 KiB).
  mdbg is only ever asked for pages the walk has just seen present, so it has nothing to fault in.
  Its syscall reports no error when it copies nothing (seen: zeros "read" from address 0x10), so
  marks are placed in the buffer and must be overwritten (`place_marks` / `marks_gone`); a failure
  falls back to the direct map, three in a row turn mdbg off for that access.
- Table pages and the "is it still the same process" answer are reused for 20 ms (`kFreshMs`): a
  scan over a mostly unmapped 8 GiB reservation is tens of thousands of failing reads in a row
  (2.5 us each now). Writes never use kept table pages.
- Read speed (4 MiB chunks, halved where a read fails):

  | | before | after |
  |---|---|---|
  | 16 MiB (ordinary memory) | 193 MB/s | 2700-4000 MB/s |
  | 256 MiB (mostly direct memory) | 44 MB/s | 480-515 MB/s |
  | 1 GiB of address space (541 MB present, 32529 missing pages) | not run | 1.7 s |

## PS4 games: thousands of unnamed mappings (Red Dead Redemption 2, CUSA08519, 11.40, 2026-11-12)

- They really have no name. 8619 of the game's 9088 kernel entries map one and the same vm object, the
  process's **direct memory** (offset in it = physical address, `kve_type` 4, ~9000 references), and
  their name field at 0x150 is all zeros (a few hold a cleared name: first byte 0, `(NoName)…` behind it).
  The kernel walk reads them right; there is nothing to fix in the names.
- What sets them apart: that shared object, and Sony's GPU bits in the protection byte (0x64): `0x33`
  (CPU rw + GPU rw) for the game's data and graphics, `0x11` (CPU r + GPU r: 2.8 GB of read-only
  resources), against `0x03`/`0x01` for libraries, stacks and `anon:` heaps of the system allocator.
  Nothing in the entry (bytes 0x40-0x80, 0x140-0x170) tells graphics from data: both are `0x33` views of
  the same object. The page tables do.

## Graphics memory (`kGraphics`)

- Rule: the first present page (of the first 64 pages) of a mapping has PWT or PCD set (`pte_is_graphics`):
  graphics memory is the only write-combined / uncached memory of a game. Measured on every mapping of
  RDR2: `0x0f7` on the 3 graphics mappings (1.48 GB, all present) and `0x87f` on `SceGnmDingDong` (the GPU
  doorbell); `0x067` (direct-memory data), `0x025` (read-only GPU resources), `0xc67/0xc65/0xc25/0xca5/0xc27`
  (everything else) never have them.
- Read speed (4 MiB through mdbg): graphics 124 MB/s, direct-memory data 320 MB/s, read-only resources 560 MB/s.
- Cost: one walk with fresh table pages per `regions()` call, only for mappings not seen before:
  `GraphicsMarks` keeps each verdict by (start, end, offset in the object); a mapping replaced at the
  same place has another offset, a mapping that is gone is forgotten, one with nothing present yet is
  probed again next time (and is not marked meanwhile). DMAP backend only (firmware >= 8.40).
  `regions()` of RDR2 (4659 regions) took 0.48 s with the marks, the same as without.
- The bit keeps graphics apart when touching regions are joined (`normalize_regions` compares protection).

## Primitives and where they come from

| what | primitive | source |
|---|---|---|
| firmware rule | `>= 0x840` -> DMAP, below -> mdbg | `util/source/cheats/memory_backends.cpp` (`MemoryBackendFactory::create`); firmware from the SDK's `kernel_get_fw_version() >> 16` |
| read, fw >= 8.40 | `onion_proc_dmap_init` once in `open`; own cached table walk, then `onion_proc_copyout_phys` per physical run, or `mdbg_copyout` for slow (direct) memory | `libonion_proc/source/proc_dmap.cpp`, SDK `ps5/mdbg.h` |
| write, fw >= 8.40 | every page translated first (so a write never stops half way), then `onion_proc_copyin` | same |
| read/write, fw < 8.40 | `mdbg_copyout` / `mdbg_copyin` after checking the range against the map (cached 1 s): mdbg reports no error for a hole | SDK `ps5/mdbg.h` |
| process list | `sysctl kern.proc.proc` + `ki_comm`, as `libonion_proc/source/proc_query.cpp` | SDK `sys/user.h` |
| title id | `sceKernelGetAppInfo(pid)`, title id at offset 16 | `util/source/util_platform.c` (`app_info_t`) |
| "is a game" | has a title id that is not `NPXS…` (no SceSystemService needed) | own rule |
| map: ranges, protection | `sysctl kern.proc.vmmap.<pid>` | used on the own pid in `kbm_agent/source/kbm_hooks.cpp` |
| map: names | walk of the kernel's `vm_map_entry` list (`proc + KERNEL_OFFSET_PROC_P_VMSPACE`), layout from `detect_map_entry_layout()` | detected at run time, see above |

Behaviour worth knowing:
- `regions()` asks the kernel on every call; only the graphics verdicts below are kept. Ranges come from the sysctl; the kernel
  walk only adds names to entries with the same start. If the sysctl gives nothing, the kernel walk
  is used alone, and only if every entry looks sane (page aligned, start < end, user space).
  Touching entries with the same protection and name are joined.
- A read fails as a whole when one page in it is not present (unmapped, or reserved and never
  touched). Nothing is copied then. Callers that want the readable parts must retry
  smaller (page size 0x4000).
- The DMAP path ignores page protection: reads work on execute-only code, writes work on read-only
  pages. A write goes to the physical page, so a page shared with another process (library code)
  changes for both. Same as the cheats.
- Every call first checks the pid still belongs to the process that was opened (start time via
  `sysctl kern.proc.pid`); after the game exits all calls return false / an empty map. The window
  between that check and the copy is not closed (the cheats have the same window).
- One mutex per `ProcessSource` serialises every kernel read/write of all its accesses, because the
  SDK's kernel channel is shared. A multi-megabyte read holds it for its whole length: readers of
  single values wait behind a scan chunk. Keep scan chunks at a few MB.

## No names right after a game start (2026-11-12, RDR2 on 11.40, live test)

- Seen: `GET /regions` 10 ms after attaching to a game that was still loading: 4336 regions, **none named**
  (so `system:false` excluded nothing); eight minutes later 369 of 4712 named.
- Reading of it: `regions()` takes two readings that are not one moment, the sysctl map (a tenth of a second
  for 9000 entries) and then the kernel's list. A loading game maps, frees and re-protects memory in between.
  One entry with the same start and another protection makes `names_agree` refuse every name; an entry freed
  during the walk breaks the walk; and if the layout was not known yet, `detect_map_entry_layout` finds no
  unique answer. Each of them ends in "no names for this call".
- Change: `regions()` reads both again, twice at most, when the names were refused. A process whose two maps
  never agree (SceShellUI) is not asked three times on every call: after three calls in a row without names
  the retry stops until a call has names again (`nameless_calls_`).
- **Not verified on a console**: that the cause is the race, and that the
  second or third reading agrees while a game loads. If it does not, the next thing to try is to accept the
  names when only a small part of the shared entries (under 1 %) differs in protection.

## Still established by reading only

- Every firmware but 11.40 and 13.42: that the detection finds the layout there (if it does not, no
  names), the speed figures, and whether mdbg reads work there at all (the marks catch a silent failure
  and the direct map takes over).
- The 8.40 backend threshold (`backend_for_firmware`) is still a version compare, copied from the cheats.
  It could be probed instead: Dmap when `onion_proc_dmap_init` succeeds and one present page read through
  the direct map equals `mdbg_copyout` of the same page, else Mdbg. Not changed: no console below 8.40 to
  test it on, and the direct-map path itself rests on `pmap_offset()` in `libonion_proc` (a firmware table
  of vmspace offsets, 1.xx / 3.xx / 6.xx+).
- The whole mdbg backend of firmware below 8.40: no test console runs it. Its reads and
  writes are now refused outside the mapped regions, but a read of mapped, never touched memory
  would make the kernel allocate those pages in the game. Unverified, and a reason to prefer the
  direct-map path there too once someone can test it.
- `kinfo_proc` layout: the SDK's `sys/user.h` struct is assumed equal to the console's for the
  fields used (pid, comm, start time); the record itself is longer on the console.
- That the SDK's `kernel_copyout` is not thread-safe (assumed, hence the one mutex).
- The SDK caches `kernel_get_proc()` results by pid and never drops them: after a game exits and
  its pid is reused, the kernel walk would start from a stale address. The start-time check
  (`same_process`) runs first and the walk's pointers are validated, but the names could be
  another process's until the HEN is reloaded. Not observed.

## Runtime checks (game running; all done on 11.40)

1. `list()`: the game is first, name `eboot.bin`, title id like `PPSA…`/`CUSA…`; ShellUI shows `NPXS…`.
2. `open(game pid)` is not null; `open(999999)` is null.
3. `regions()`: count > 50, sorted, no overlaps, at least one `r-x` and many `rw-`. Note whether names
   are present ("executable", library names, "anon:…"): none at all means the kernel offsets are wrong.
4. To tell which map source works: log the sysctl result size once (0 = refused for another pid).
5. Read 16 bytes at the start of the first executable region of the game: `7f 45 4c 46` or code
   bytes, twice the same.
6. Read across two touching regions in one call: succeeds. Read starting 8 bytes before the end of
   the last region into unmapped space: returns false, no crash.
7. Write then read back at a harmless address (a `rw-` page of the game's data, restore the old
   bytes after): equal. Then write to an unmapped address: false.
8. Speed: read 256 MiB of `rw-` regions in 4 MiB chunks, report MB/s (compare with the estimate).
9. Two threads reading for 10 s while a third calls `regions()`: no failure, no hang.
10. Close the game with an access still open: `read`, `write` return false, `regions()` is empty.
11. Both consoles (11.40 and 13.42). 13.42: names checked without a game (2026-11-12), the rest not.
