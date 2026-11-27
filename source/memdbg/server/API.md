# Memory Debugger API v1, as implemented in `server/`

In the HEN every path below sits under `/api/v1/memdbg` (`/api/v1/scan/first` is
`/api/v1/memdbg/scan/first`) and replies come in the site's envelope (`site/`, `docs/memdbg.md`).
The transport rules below are those of `server/http.cpp`, which the host tests use. Every example
below is checked by `server/tests/test_api.cpp`.

## Rules for every request

- One request per connection: the server always answers `Connection: close` (no keep-alive).
- Bodies are JSON objects (UTF-8). `Content-Type` is not checked. `Transfer-Encoding: chunked` is
  refused (501): send `Content-Length`.
- Limits: headers 8 KiB and 64 lines (431), body 1 MiB (413), one read 5 s, whole request 10 s (408),
  JSON nesting 32 levels, 32 connections waiting (503 `server busy`).
- CORS: every reply carries `Access-Control-Allow-Origin: *`, `-Allow-Methods: GET, POST, PATCH,
  DELETE, OPTIONS`, `-Allow-Headers: Content-Type`, `-Allow-Private-Network: true`. `OPTIONS` on any
  path answers 204 with no body.
- `session`: in the JSON body or in the query string (`?session=`), on any method. `GET` requests
  read all their parameters from the query string; `DELETE` takes `session` from the query.
- A field that is `null` counts as not given. Unknown fields are ignored.
- Errors: `{"error": "text"}` with

| status | when |
|---|---|
| 400 | bad JSON, a missing or malformed field, `session` missing |
| 403 | attach asked for a process that is not the running game |
| 404 | unknown session, process, table entry or path |
| 405 | known path, wrong method (with an `Allow` header) |
| 409 | wrong moment: a job is running, nothing to undo, no first scan yet, pointer leads nowhere, no room for a dump |
| 422 | the memory there cannot be written, or read for a freeze |
| 429 | 4 sessions exist already |
| 500 | the process is listed but cannot be opened |

## Numbers and values

- **Addresses** go out as `"0x10000"`. On input an address, size, offset, limit, pid or id may be a
  hex string `"0x10000"`, a decimal string `"65536"` or a JSON number `65536` (no fraction or exponent).
- **Typed values** (`value`, `value2`, `previous`, `frozenValue`), by `type`:

| type | out | in |
|---|---|---|
| i8 u8 i16 u16 i32 u32 | JSON number `-2` | number, `"-2"`, or hex `"0xfffffffe"` (hex may spell the bit pattern of a signed type) |
| i64 u64 | decimal string `"18364758544493064720"` | the same, hex string, or a JSON number (kept exact) |
| f32 f64 | JSON number `1.5`; `"NaN"`, `"Infinity"`, `"-Infinity"` as strings | number or numeric string |
| bytes | hex string without spaces `"68656c"` | hex string, spaces allowed `"68 65 6C"` |
| utf8 utf16 | string, cut at the first NUL; bytes that are not valid text become U+FFFD | non-empty string |

  A value that cannot be read right now is `null`. Out of range (`256` for u8) is a 400.
- **Hex dumps** (`hex`): lower case, no spaces, two digits per byte.
- **Byte ranges** (`readable`, `changed`): `[[offset, length], ...]` relative to the window start.

## Processes and sessions

```
GET /api/v1/info
-> {"version":1,"attached":false,"sessions":[]}
-> {"version":1,"attached":true,"pid":42,"sessions":[{"session":"s1-5f3a9c01","pid":42,"name":"eboot.bin","titleId":"PPSA01234"}]}

GET /api/v1/processes                       (the running game only)
-> [{"pid":42,"name":"eboot.bin","titleId":"PPSA01234"}]

POST /api/v1/attach  {"pid":42}
-> {"session":"s1-5f3a9c01","pid":42,"name":"eboot.bin","titleId":"PPSA01234"}
   403 not the running game / 404 no such process / 500 cannot open the process / 429 too many sessions: detach one first

POST /api/v1/detach  {"session":"s1-5f3a9c01"}
-> {"detached":true}                        (cancels the session's running job)

GET /api/v1/regions?session=s1-5f3a9c01
-> [{"start":"0x10000","end":"0x10100","size":256,"protection":"rw-","graphics":false,"name":"anon:heap"}, ...]
```

## Modules and module-relative addresses

```
GET /api/v1/modules?session=..            (reads the memory map now)
-> [{"name":"executable","kind":"executable","base":"0x400000","end":"0x414000","size":32768,"protection":"rwx","regions":2},
    {"name":"libgame.prx","kind":"library","base":"0x800000","end":"0x804000","size":16384,"protection":"rw-","regions":1}]
```

A module is the executable or one library: every region of one name (`executable`/`eboot.bin`, `*.prx`,
`*.sprx`, `*.so`). `base` is its lowest region's start, `end` its highest end, `size` the bytes mapped
(the gaps between its regions left out), `protection` the union of its regions. A named heap
(`SceLibcHeap`) or a thread's stack is not a module. Sorted by `base`.

Every address the API hands out that lies inside a module's region carries `"module":"libc.prx+0x2a000"`
beside it (the name, `+`, the offset from the module's `base`): items of `scan/results` and
`search/results`, table entries (the resolved `address`), `view/inspect`. Outside every module the field
is absent. Such an address is the same after the game is started again; a heap address is not.

The module map behind this is kept per session for 30 s (a big game's map takes half a second to read);
`GET /modules` and `GET /regions` renew it at once.

`graphics`: graphics memory (the console side tells it from the page flags). It reads at about
120 MB/s, a fifth of other memory, and holds textures and GPU buffers, not game values.

Every attach makes a new session (at most 4); `info.pid` is the newest one's. A page that lost its
session id after a reload finds it in `info.sessions`.

## Scan

One job (a scan, a search or a memory dump) runs per session at a time; starting another answers 409
`a scan or search is already running`. Reads, writes, the table and the viewer work meanwhile.

```
POST /api/v1/scan/first
  {"session":"..","type":"i32","compare":"exact","value":100,
   "value2":200,                 between only
   "alignment":4,                1..4096; default: the type's size, 1 for bytes/utf8/utf16
   "tolerance":0.25,             f32/f64 only; without it floats match rounded to the digits typed
   "regions":{"writable":true,"executable":false,"graphics":false,"system":false,
              "start":"0x10000","end":"0x20000"}}
-> the status object below, "state":"running"

POST /api/v1/scan/next  {"session":"..","compare":"increased_by","value":1}
-> status; 409 "no first scan to narrow" before a first scan

GET /api/v1/scan/status?session=..
-> {"state":"idle","progress":0,"count":0,"truncated":false,"elapsedMs":0}
-> {"state":"running","progress":0.31,"count":12,"truncated":false,"elapsedMs":840,"type":"i32"}
-> {"state":"done","progress":1,"count":3,"truncated":false,"elapsedMs":2210,"type":"i32"}
-> {"state":"done","progress":1,"count":268435456,"truncated":true,"elapsedMs":67300,"type":"i32","covered":0.55}
-> {"state":"failed", ..., "error":"text"}

POST /api/v1/scan/cancel {"session":".."}   -> status, at once; poll until state is "cancelled"
POST /api/v1/scan/reset  {"session":".."}   -> status "idle"; 409 while running
POST /api/v1/scan/undo   {"session":".."}   -> status with the earlier count (and "elapsedMs":0); 409 "nothing to undo"

GET /api/v1/scan/results?session=..&offset=0&limit=100     (limit: default 100, capped at 1000)
-> {"count":3,"offset":0,"items":[
     {"address":"0x10000","value":100,"previous":100},                 "module":"executable+0x1c0" too, inside a module
     {"address":"0x10008","value":101,"previous":100},
     {"address":"0x10010","value":null,"previous":100}]}    409 "the scan is running" while running
```

`truncated` and `covered`: a result set holds as many hits as fit (the values go to a work file on the
console: at most a quarter of the free space, 16 GiB at most; without a work folder 64 MiB of RAM). A first
scan that runs out of room stops there, `truncated` is true, and `covered` (0..1) says how much of the chosen
memory it had walked: hits in the rest are **not** in the set, so narrowing it cannot find a value that lives
there. `covered` stays in the status through the next scans, and is absent when everything was walked. An
unknown-value scan keeps every value it walks (2 GB of game data = 2 GB of work file): it is the one that
runs into this; scan a smaller range (`regions.start`/`end`) then.

`regions` (scans and all four searches; every part optional, all must hold):

| field | meaning |
|---|---|
| `writable`, `executable`, `graphics` | `true`: only such regions, `false`: none of them, absent: either |
| `system` | `false` leaves out the console's own mappings, told by name: `stack guard` and names that start with `Sce` (or `/Sce`) without `Heap` or `Tls` in them (GPU driver `SceGnm*`/`SceAgc*`, `SceKernelInternalMemory`, network, NP, voice and audio buffers, system thread stacks). `SceLibcHeap` (the game's malloc), `SceKernelPrimaryTcbTls`, `SceSaveDataHeap` and every unnamed mapping stay. `true` or absent: kept |
| `start`, `end` | regions are cut to `[start, end)` |

A **scan** without `regions` walks everything readable. A **search** without `regions` looks at game data
only (`{"writable":true,"executable":false,"graphics":false,"system":false}`, the page's "Game data"): a
pointer search over everything read 6 GB of a game in 27 s, textures and GPU buffers included, against 2 GB in
5 s. Everything readable is `"regions":{}`; code is `{"executable":true}`.

Unreadable regions are never scanned. The page's presets: "Game data" = `{writable: true, executable:
false, graphics: false, system: false}`, "Writable" = `{writable: true, graphics: false}`, "Code" =
`{executable: true}`, "All" = `{}`.

`compare`, first scan: `exact not greater less between unknown`. Next scan: all of those except
`unknown`, plus `changed unchanged increased decreased increased_by decreased_by`. `value` is required
for `exact not greater less between increased_by decreased_by`, `value2` for `between`.
For `bytes`, `utf8`, `utf16`: first scan `exact` only; next scan `exact not changed unchanged`.
A searched bytes/text value is at most 256 bytes. The next scan uses the first scan's type.
After a cancelled or failed first scan the result set is empty.

## Memory

```
POST /api/v1/read  {"session":"..","address":"0xfffc","size":8}        size 1..262144
-> {"address":"0xfffc","hex":"0000000001020304","readable":[[4,4]]}    unreadable bytes are 00

POST /api/v1/write {"session":"..","address":"0x10004","type":"i32","value":-2}  -> {"written":4}
POST /api/v1/write {"session":"..","address":"0x10008","hex":"AA bb cc"}         -> {"written":3}
   400 for both forms at once; 422 "the memory cannot be written there"; at most 65536 bytes
```

## Table

```
GET /api/v1/table?session=..
-> [{"id":1,"label":"Gold","address":"0x10000","type":"i32","value":500,"frozen":false,"freezeMode":"exact"},
    {"id":2,"label":"HP","address":"0x10048","pointer":{"base":"0x10080","offsets":["0x8"]},
     "type":"u16","value":77,"frozen":true,"freezeMode":"never_decrease","frozenValue":77},
    {"id":5,"label":"Ammo","address":"0x30000948","pointer":{"module":"executable","base":"0x10120",
     "offsets":["0x18","0x80","0x48"]},"type":"u32","value":77,"frozen":false,"freezeMode":"exact"},
    {"id":6,"label":"","address":"0x610120","module":"executable+0x10120","pointer":{"module":"executable",
     "base":"0x10120","offsets":[]},"type":"u64","value":"805306624","frozen":false,"freezeMode":"exact"},
    {"id":3,"label":"","address":"0x10000","type":"bytes","length":2,"value":"f401","frozen":false},
    {"id":4,"label":"","address":null,"pointer":{"base":"0x500","offsets":["-0x10","0x0"]},
     "type":"utf8","length":16,"value":null,"frozen":false}]

POST /api/v1/table {"session":"..","label":"Gold","address":"0x10000","type":"i32"}
POST /api/v1/table {"session":"..","label":"HP","pointer":{"base":"0x10080","offsets":[8]},"type":"u16"}
POST /api/v1/table {"session":"..","address":"0x10000","type":"bytes","length":2}
POST /api/v1/table {"session":"..","label":"Ammo","type":"u32",
                    "pointer":{"module":"executable","base":"0x10120","offsets":["0x18","0x80","0x48"]}}
-> the new entry, in the shape above

PATCH /api/v1/table/1?session=..  {"label":"Coins","value":900,"type":"i32","length":4,
                                   "frozen":true,"frozenValue":900,"freezeMode":"exact"}   any subset, at least one
-> the entry after the change
DELETE /api/v1/table/2?session=..  -> {"deleted":2}

GET /api/v1/table/export?session=..
-> {"version":1,"entries":[{"label":"Coins","address":"0x10000","type":"i32"},
     {"label":"HP","pointer":{"base":"0x10080","offsets":["0x8"]},"type":"u16"},
     {"label":"","address":"0x10000","type":"utf8","length":4}]}
POST /api/v1/table/import {"session":"..","version":1,"entries":[...]}  -> {"imported":3}
```

- Give `address` or `pointer`, never both. A pointer path is `[[base] + offsets[0]] + offsets[1] ...`
  with 1 to 16 offsets (numbers or strings, may be negative); `address` is where it leads now, or
  `null`. `label` is at most 128 bytes.
- `pointer.module` (optional; the exact name of a module as `GET /modules` lists it): `base` then counts
  from that module's `base`, so the entry finds its value again after the game is started again. With a
  module the path may have no offsets (`"offsets":[]`): an address inside the module. A module that is
  not loaded makes `address` and `value` `null`. Where a module starts is asked once and kept (30 s; 5 s
  while it is missing): the freeze loop does not read the memory map on every tick. Export and import
  carry `module`. `length` (1..4096, default 16) exists for bytes/utf8/utf16 only.
- `PATCH value` writes memory now (409 when the pointer leads nowhere, 422 when the write fails).
- Freezing: `frozen:true` without `frozenValue` holds the value memory has at that moment (422 when it
  cannot be read). A new `value`, `type` or `length` on a frozen entry moves the frozen value with it.
  `frozenValue` appears only while frozen. `freezeMode` (every entry has one, `exact` by default; also
  accepted on POST): `exact` writes the frozen value back on every change, `never_decrease` only when the
  value falls below it, `never_increase` only when it rises above it (numbers only; text and bytes are
  held exactly). Export leaves it out, like the frozen state.
- Import appends, all or nothing. It checks every entry first: one bad entry (`entries[1]: type is required`)
  and nothing is added; and when the table refuses one while adding (it holds 1024 entries:
  `entries[24]: table full: nothing was imported`), the ones added before it are taken out again. The exported document plus a `session` field is a valid import body.

## Search

Same job model as the scan; the status object has one more field, `kind`.

```
POST /api/v1/search/pattern  {"session":"..","pattern":"48 8B ?? 05","regions":{...}}
POST /api/v1/search/text     {"session":"..","text":"hello","encoding":"utf16","caseSensitive":false}
POST /api/v1/search/pointers {"session":"..","target":"0x10010","maxOffset":"0x10"}
POST /api/v1/search/paths    {"session":"..","target":"0x20003048","maxOffset":"0x1000","depth":3,"regions":{...}}
-> {"state":"running","progress":0,"count":0,"truncated":false,"elapsedMs":0,"kind":"pattern"}

GET  /api/v1/search/status?session=..    POST /api/v1/search/cancel {"session":".."}
GET  /api/v1/search/results?session=..&offset=0&limit=100
-> {"count":2,"offset":0,"items":[{"address":"0x20000"},{"address":"0x20005"}]}                pattern, text
-> {"count":2,"offset":0,"items":[{"address":"0x10040","value":"0x10010","offset":"0x0"},
                                  {"address":"0x10048","value":"0x10000","offset":"0x10"}]}    pointers
-> {"count":2,"offset":0,"items":[                                                              paths
     {"address":"0x800040","module":"libgame.prx+0x40",
      "pointer":{"module":"libgame.prx","base":"0x40","offsets":["0x48"]},"resolved":"0x20003048"},
     {"address":"0x410120","module":"executable+0x10120",
      "pointer":{"module":"executable","base":"0x10120","offsets":["0x18","0x80","0x48"]},"resolved":"0x20003048"}]}
```

- `pattern`: pairs of hex digits, `?` is a wildcard nibble (`??` a whole byte, `4?` half), spaces
  optional, at most 256 bytes, at least one fixed nibble.
- `text`: 1..256 bytes; `encoding` defaults to `utf8`, `caseSensitive` to `true`.
- `pointers`: finds pointers `value` with `target - maxOffset <= value <= target`; `offset` is
  `target - value`. `maxOffset` defaults to 4096.
- `paths`: chains of pointers that lead from a module to `target`, so that the value is found again after
  the game is started again: `target == [...[[module base + base] + offsets[0]] + offsets[1]...] + offsets[n-1]`.
  `depth` (1..8, default 3) is the longest chain looked for, `maxOffset` (default 4096, at most 0x100000)
  the largest offset of one step. The shortest chains come first. Each item is the chain's first pointer
  (`address`, with its `module` text), the chain as the table's own `pointer` object (`POST /table` takes it
  as it is, with a `type`), and `resolved`: where the chain leads at this moment, `null` when a pointer on
  the way cannot be read. Cost: `depth` passes over the chosen regions (the page asks for "Game data");
  only 8-byte aligned pointers; at most 10000 chains and 100000 candidates per level are kept (`truncated`).
  A map without module names (see `access/NOTES.md`) fails the job with `error`. The game runs meanwhile, so
  a chain can be stale: check `resolved`, and the entry again after a restart.
- A new search replaces the last search's results.

## View

```
GET /api/v1/view/inspect?session=..&address=0x10000
-> {"address":"0x10000","readable":64,"hex":"41004200ffffffff0000000000000000",
    "values":{"i8":65,"u8":65,"i16":65,"u16":65,"i32":4325441,"u32":4325441,
              "i64":"-4290641855","u64":"18446744069418909761","f32":6.061234e-39,"f64":"NaN",
              "pointer":"0xffffffff00420041","utf8":"A","utf16":"AB.."}}

GET /api/v1/view/changes?session=..&address=0x10000&size=8          size 1..262144
-> {"address":"0x10000","first":true,"hex":"41004200ffffffff","readable":[[0,8]],"changed":[]}
-> {"address":"0x10000","first":false,"hex":"41090900ffffff00","readable":[[0,8]],"changed":[[1,2],[7,1]]}
```

The viewer (`read`, `view/inspect`, `view/changes`) keeps the memory map for 2 s instead of listing it on
every request (a tenth of a second for a big game, several times a second while the Memory view is open).
A read that fails has it listed again, at most once a second. So a region the game maps shows up in the
viewer within 2 s; scans, searches and dumps always list the map when they start.

`inspect` also carries `"module":"executable+0x1c0"` when the address lies in a module.
`inspect` looks at up to 64 bytes: `readable` is how many are readable from the address on, `hex` the
first 16 of them, and a type whose bytes are not all readable is `null`. `changes` compares with the
previous call for the same window; `first` is true when there was none.

## Memory dump

A range of the game's memory written to a file on the console, as it is: byte `k` of the file is the byte
at `start + k`. The file is fetched with the site's file manager (`/api/v1/files/download?path=`).

```
POST /api/v1/dump {"session":"..","module":"libgame.prx"}                         a module's whole span
POST /api/v1/dump {"session":"..","start":"0x20003040","end":"0x20003050","label":"hp"}
POST /api/v1/dump {"session":"..","start":"0x20003040","size":16}                 end or size, one of them
-> {"state":"running","progress":0,"count":0,"truncated":false,"elapsedMs":0,"start":"0x800000","end":"0x804000",
    "size":16384,"file":"PPSA01234-libgame.prx-0x800000-0x804000.bin",
    "path":"/data/AniketosHEN/memdbg/dumps/PPSA01234-libgame.prx-0x800000-0x804000.bin"}
   400 a bad range, or more than 2 GiB / 404 no such module / 409 a job is running, dumps are not set up
   (no folder was given to the server), or "not enough free space: the dump takes 16 MB and 1024 MB must stay free"

GET  /api/v1/dump/status?session=..
-> {"state":"idle","progress":0,"count":0,"truncated":false,"elapsedMs":0}
-> {"state":"done","progress":1,"count":16384,"truncated":false,"elapsedMs":12,"start":"0x800000","end":"0x804000",
    "size":16384,"file":"..","path":"..","unreadable":0}
POST /api/v1/dump/cancel {"session":".."}   -> the status, at once; poll until state is "cancelled"
```

- `count` is the bytes written so far. `unreadable` (when done): how many of them are zeros that stand for
  memory that could not be read (a gap between regions, an unreadable region, a page that was never
  touched). A module's dump covers `base` to `end`, so the gaps between its regions are such zeros.
- `module` takes a name of `GET /modules`; `eboot` and `eboot.bin` mean `executable`. `label` (optional) goes
  into the file name; only letters, digits, `.`, `_`, `-` are kept, 48 at most.
- The file is `<title id, or "pid<n>">[-<label>]-<start>-<end>.bin` in the server's dump folder (the HEN:
  `/data/AniketosHEN/memdbg/dumps`, made on the first dump). The same range dumped again replaces the file.
  `path` is there while the job runs and when it is done; a cancelled or failed dump removes its file.
- Limits: 2 GiB per dump, and 1 GiB must stay free on the disk after it. The dump reads 1 MiB at a time and
  holds nothing else in memory. It only reads the game.
- shortcut: old dumps are listed and deleted with the file manager, not here.

## Log lines

When the server is given a log function (`ServerOptions::log`; the HEN writes them to the util daemon's log
with the prefix `[memdbg]`), every scan, search and dump leaves one line when it starts and one when it ends:

```
start scan first s3-5f3a9c01 pid 3592: i32 exact, writable=yes executable=no graphics=no system=no
done scan first s3-5f3a9c01 pid 3592: 62940 in 7130 ms
start search pointers s3-5f3a9c01 pid 3592: all
cancelled search pointers s3-5f3a9c01 pid 3592: 0 in 2050 ms
start dump s3-5f3a9c01 pid 3592: 0x800000-0x804000
failed dump s3-5f3a9c01 pid 3592: 0 in 12 ms, writing the file failed: No space left on device
```

The end line carries the hits kept (a dump: the bytes written), `(truncated)` when the set was cut, the time,
and the error of a failed job. Reads, writes and table changes are not logged.

## Where this differs from docs/memdbg.md

Extensions:
- `regions.graphics`, `regions.system`, `graphics` in the region list.
- `info.sessions`; `type` in the scan status; `kind` in the search status; `offset` in results pages.
- `length` on bytes/utf8/utf16 table entries; `regions` on text and pointer searches too.
- `session` is accepted in the body or the query on every method.
- `inspect` adds `pointer`; `changes` returns the window (`hex`, `readable`) with the changed ranges.
- Nibble wildcards in patterns.
- `GET /modules`, the `module` text beside addresses, `pointer.module`, `search/paths`, `/dump`.
- `covered` in the scan status; searches default to game data; the log lines.

Decisions the document left open:
- 64-bit integer *values* are decimal strings (addresses stay `0x` hex); integers up to 32 bits and
  floats are JSON numbers; NaN and infinities are strings.
- Pointer offsets go out as hex strings (`"0x8"`, `"-0x10"`).
- One job per session covers scans and searches together, not one each.
- `cancel` returns at once; the state turns to `cancelled` when the engine has noticed.
- Export leaves the frozen state out, so importing a file never starts writing to a game.
- `bytes`/`utf8`/`utf16` scans take only the compares that mean something for them.

Deviations:
- No keep-alive and no chunked request bodies.
- `POST /api/v1/table/import` takes `{session, entries}` (the exported document plus `session`),
  not a bare document.
