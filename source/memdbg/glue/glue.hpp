/* Memory Debugger: the API's backend (server/api.hpp) over the real parts:
 * scans on core/, the table on table/ with its freeze loop, searches on
 * search/, the viewer on view/. */
#pragma once

#include "server/api.hpp"

namespace memdbg {

struct GlueOptions {
  /* Where a scan keeps the value bytes of its hits ("<dir>/scan-<n>.<k>", removed on reset and
   * detach; leftovers of an earlier run are removed at start). Empty: in RAM, within max_ram_bytes. */
  std::string spill_dir;
  /* Per result set; two can be alive (current + undo). Lowered to a quarter of the free space, which is
   * the limit that counts: an unknown-value scan keeps every value it walks (2 GB for 2 GB of game data),
   * and a fixed 1 GiB cut such a scan off half way through a big game. */
  uint64_t spill_cap_bytes = 16ull << 30;
  uint64_t max_ram_bytes = 64ull << 20; /* per result set: the hit runs (and the values without a spill dir) */
  uint64_t max_blob_hits = 100000;      /* bytes/utf8/utf16 scans and every search */
  int tick_ms = 100;                    /* frozen entries are rewritten this often */
};

/* Owns the freeze thread; must outlive the server it is given to. */
std::unique_ptr<api::Backend> make_backend(GlueOptions options = {});

} // namespace memdbg
