# Memory Debugger

A memory viewer and editor for the game that is running, in the spirit of Cheat Engine: find a value
by searching and narrowing, watch it, change it, freeze it. It is the Memory Debugger page of the
Games section of the Connect website (`connect_site/js/tabs/console/memdbg.js`), with its strings in
all 14 site languages.

## Where it runs

The engine is built into util. `source/util/source/connect/api/memdbg.cpp` serves it under
`/api/v1/memdbg/...` and hands each request to the engine through `source/memdbg/site/`, which strips
the prefix and wraps the reply in the site's envelope. Every request needs the site's session; anything
that changes memory, the table or a job also needs `X-AK` and a matching `Origin`. There is no TV
approval: its dialog waits for Home, which the game hides (as for cheats). Nothing runs until the page
asks: the engine and its freeze thread start on the first request and stay until util ends.

## Parts

All code lives in `source/memdbg/`, one folder per part, each with one header
`<part>/<part>.hpp` in `namespace memdbg`.

| folder | what |
|---|---|
| `include/memdbg/` | shared types: `ValueType`, `Region`, `ProcessInfo`, `MemoryAccess`, `ProcessSource`; `FakeMemory` and the test macros |
| `core/` | the scan engine: first scan, next scans, unknown initial value, undo, result storage |
| `access/` | the console side: process list, memory map with names, reads and writes (`access/NOTES.md` has what was measured) |
| `search/` | byte patterns with wildcards, text, pointers, pointer paths |
| `table/` | the address table: saved entries, live values, freezing, pointer paths |
| `view/` | memory window, data inspector, region summary, change tracking, the module map |
| `dump/` | a range of memory written to a file (zeros where it cannot be read), cancellable |
| `server/` | the JSON API on top of the other parts (`server/API.md`) |
| `glue/` | the API's backend over core/table/search/view, and the thread that keeps frozen entries written |
| `site/` | the bridge to the Connect server: path prefix and envelope |

Rules of the code:
- C++20, `-Wall -Wextra -Werror`, no exceptions and no RTTI on the console build. A source that needs
  console headers is named `*_ps5.cpp` and stays out of the host build. No global state: classes with
  explicit owners.
- A game has gigabytes of memory and a console has little spare: no part holds the whole memory or one
  heap object per hit. Reads go in chunks of a few MB, results are compact and capped, and the API says
  so (`truncated`). Every loop over memory is cancellable and reports progress.
- Reads fail all the time (unmapped pages, the game exits): that is handled, never a crash or an endless loop.
- Writes are the user's explicit action only. Nothing writes on its own except freezing an entry the
  user froze.

## API (version 1, all JSON, addresses and 64-bit values as strings: "0x7f0012a000")

Every reply is in the site's envelope: `{"data": ...}`, or HTTP 4xx/5xx with
`{"error": {"code", "message"}}`. `session` is returned by attach. The full reference, with every
field and status, is `source/memdbg/server/API.md` (written without the `/memdbg` part of the path).

- `GET /api/v1/memdbg/info` -> `{version, pid?, attached}`
- `GET /api/v1/memdbg/processes` -> `[{pid, name, titleId}]` (the running game only)
- `POST /api/v1/memdbg/attach {pid}` -> `{session, pid, name, titleId}`; `POST /api/v1/memdbg/detach {session}`
- `GET /api/v1/memdbg/regions?session=` -> `[{start, end, size, protection: "rw-", graphics, name}]`
- Scan (one scan per session at a time, runs in the background):
  - `POST /api/v1/memdbg/scan/first {session, type, compare, value?, value2?, alignment?, regions?: {writable?: true, executable?: false, graphics?, system?, start?, end?}}`
    `type`: i8 u8 i16 u16 i32 u32 i64 u64 f32 f64 bytes utf8 utf16.
    `compare`: exact, not, greater, less, between, unknown (first scan only), and for the next scans
    changed, unchanged, increased, decreased, increased_by, decreased_by.
    Floats: `tolerance` optional (default: rounded match as Cheat Engine's "rounded (default)").
  - `POST /api/v1/memdbg/scan/next {session, compare, value?, value2?}`
  - `GET /api/v1/memdbg/scan/status?session=` -> `{state: idle|running|done|cancelled|failed, progress: 0..1, count, truncated, elapsedMs, error?}`
  - `POST /api/v1/memdbg/scan/cancel {session}`, `POST /api/v1/memdbg/scan/reset {session}`, `POST /api/v1/memdbg/scan/undo {session}` (back to the result set before the last next scan)
  - `GET /api/v1/memdbg/scan/results?session=&offset=&limit=` -> `{count, items: [{address, value, previous}]}` (live value re-read now, `previous` from the last scan)
- Memory: `POST /api/v1/memdbg/read {session, address, size}` -> `{address, hex, readable: [[offset, length]...]}`;
  `POST /api/v1/memdbg/write {session, address, type, value}` or `{session, address, hex}` -> `{written}`
- Table: `GET /api/v1/memdbg/table?session=` -> `[{id, label, address, pointer?: {base, offsets: [..]}, type, value, frozen, frozenValue?}]`;
  `POST /api/v1/memdbg/table {session, label, address | pointer, type}`; `PATCH /api/v1/memdbg/table/{id} {label?, type?, value?, frozen?, frozenValue?}`; `DELETE /api/v1/memdbg/table/{id}?session=`;
  `GET /api/v1/memdbg/table/export?session=` / `POST /api/v1/memdbg/table/import` (JSON document)
- Search: `POST /api/v1/memdbg/search/pattern {session, pattern: "48 8B ?? 05", regions?}`,
  `POST /api/v1/memdbg/search/text {session, text, encoding: utf8|utf16, caseSensitive}`,
  `POST /api/v1/memdbg/search/pointers {session, target, maxOffset}` -> same job/status/results model as scan
  (`GET /api/v1/memdbg/search/status`, `/results`, `POST /api/v1/memdbg/search/cancel`)
- Modules: `GET /api/v1/memdbg/modules?session=` -> `[{name, kind, base, end, size, protection, regions}]`; addresses inside a
  module carry `module: "libc.prx+0x2a000"`; a table pointer may start at `{module, base}` and then survives a game restart
- Pointer paths: `POST /api/v1/memdbg/search/paths {session, target, maxOffset, depth}` -> chains from a module to the target
- Dump: `POST /api/v1/memdbg/dump {session, module | start + end|size}` -> a file under `/data/AniketosHEN/memdbg/dumps`
  (`GET /api/v1/memdbg/dump/status`, `POST /api/v1/memdbg/dump/cancel`)
- View: `GET /api/v1/memdbg/view/inspect?session=&address=` -> the bytes there read as every type;
  `GET /api/v1/memdbg/view/changes?session=&address=&size=` -> which bytes changed since the last call

## Limits

- Scan results keep at most 32 MiB in RAM per result set (util shares the console with the game); the
  value bytes of a scan go to work files under `/data/AniketosHEN/memdbg`, removed on reset, detach and
  at the next start.
- At most 4 sessions at a time; one job (a scan, a search or a dump) per session at a time.
- Dumps go to `/data/AniketosHEN/memdbg/dumps` and are fetched with the file manager.
- A read fails as a whole when one page in it is not present; the DMAP path (firmware 8.40 and later)
  ignores page protection, as the cheats do. Firmware below 8.40 uses the mdbg syscall and has not been
  tried on a console. Details in `source/memdbg/access/NOTES.md`.
- Entry names of the memory map come from the kernel's own list, whose layout is detected at run time;
  when it cannot be detected for a process, its regions have no names.

## Tests

    make -C source/memdbg test            # every part, AddressSanitizer + UBSan
    make -C source/memdbg test PART=glue  # one part

Each `<part>/tests/test_*.cpp` is one program. `glue/tests/test_end_to_end.cpp` runs the real server,
glue and engines over `FakeMemory` through HTTP on 127.0.0.1, `site/tests/` checks the prefix and the
envelope, and `access/tests/` checks the layout detection against map entries captured on a console
(`access/tests/fixtures/`).
