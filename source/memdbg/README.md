# Memory Debugger (`source/memdbg`)

The engine of the Memory Debugger page of the Connect website: a memory viewer and editor for the
running game. util serves it under `/api/v1/memdbg/...` (`source/util/source/connect/api/memdbg.cpp`).
Design, rules and limits: `docs/memdbg.md`; the API as implemented: `server/API.md`.

## Folders

| folder | what |
|---|---|
| `include/memdbg/` | shared types (`MemoryAccess`, `ProcessSource`, `Region`), `FakeMemory`, the test macros |
| `core/` | the value scan engine: first scan, next scans, unknown initial value, undo |
| `search/` | byte patterns, text, pointers |
| `table/` | the address table: entries, pointer paths, freezing |
| `view/` | memory window, change tracking, data inspector, region summary |
| `dump/` | a range of memory written to a file |
| `server/` | HTTP transport, JSON, the API on the interfaces of `server/api.hpp` |
| `glue/` | the `api::Backend` over core/table/search/view, and the thread that keeps frozen entries written |
| `site/` | the bridge to the Connect server: path prefix and the site's envelope |
| `access/` | the console side: process list, memory map, reads and writes (`NOTES.md` has what was measured) |

A source that needs the console SDK is named `*_ps5.cpp` and stays out of the host build.

## Host tests

    make -C source/memdbg test            # every part, AddressSanitizer + UBSan
    make -C source/memdbg test PART=glue  # one part

`glue/tests/test_end_to_end.cpp` runs the real server, glue and engines over `FakeMemory` through
HTTP on 127.0.0.1.

Files on the console: the scans' work files `scan-<n>.<k>` under `/data/AniketosHEN/memdbg` (removed
on reset, detach and at the next start) and dumps under `/data/AniketosHEN/memdbg/dumps`.
