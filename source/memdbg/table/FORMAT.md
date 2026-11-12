# Address table file (format version 1)

One JSON document (UTF-8) per saved table. Written by `AddressTable::export_json`, read by
`AddressTable::import_json`. Meant to be kept per game: `titleId` plus a free-form `gameVersion`.

```json
{"format":"memdbg-table","version":1,"titleId":"PPSA15508","gameVersion":"01.004.000","entries":[
{"label":"Health","type":"f32","address":"0x7f0012a000","frozenValue":"100.5","freezeMode":"neverDecrease"},
{"label":"Name","type":"utf16","length":32,"pointer":{"module":"eboot.bin","base":"0x1a2b3c","offsets":["0x10","-0x8"]}}
]}
```

| field | | |
|---|---|---|
| `format` | required | always `"memdbg-table"` |
| `version` | required | number `1`; a higher number is rejected ("newer than this build") |
| `titleId`, `gameVersion` | optional strings | returned to the caller in the import report; the table does not compare them with the running game |
| `entries` | required array | order = order in the table |

Entry:

| field | | |
|---|---|---|
| `label` | optional string | up to 256 bytes |
| `type` | required | `i8 u8 i16 u16 i32 u32 i64 u64 f32 f64 bytes utf8 utf16` |
| `length` | required for `bytes`, `utf8`, `utf16` | bytes, 1..4096; even for `utf16` |
| `address` | string | `"0x..."` or decimal; used when there is no `pointer` |
| `pointer` | object | `base` (string, required), `module` (optional region name: `base` is then an offset from the first region with that name), `offsets` (required array of strings, may be negative: `"-0x8"`, at most 16). Address = base, then for every offset: read a 64-bit pointer there and add the offset. |
| `frozenValue` | optional string | the value as text in the entry's type (integers decimal or `0x`, floats, bytes as `"DE AD"`, strings as is) |
| `freezeMode` | optional | `exact` (default), `neverDecrease`, `neverIncrease` |

Addresses and offsets are strings because JSON numbers lose 64-bit precision.

Not stored: ids (given anew on import) and the active flag. **Imported entries are never active**:
loading a file writes nothing to the game until the user freezes an entry.

Import rules:
- The document is rejected as a whole (nothing changes) when it is not valid JSON, larger than 4 MB,
  nested deeper than 16, or `format`/`version`/`entries` are missing or wrong.
- Unknown fields are ignored everywhere.
- A bad entry (unknown type, missing or malformed address, a field of the wrong JSON type, a
  `frozenValue` that does not fit the type, ...) is skipped and reported as `"entry N: reason"`
  (N counts from 0; at most 64 reasons are kept); the other entries are imported.
- At most 1024 entries per table; the rest is skipped and reported.
- `replace` (default) swaps the table's content; otherwise the entries are appended.

A change that old readers cannot ignore raises `version`.
