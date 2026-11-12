/* Memory Debugger: a range of the process's memory written to a file, as it is
 * (byte k of the file = address start + k). Memory that cannot be read, and
 * the gaps between regions, are zeros in the file and counted. One chunk in
 * RAM at a time; cancellable; a cancelled or failed dump leaves no file. */
#pragma once

#include "memdbg/types.hpp"

#include <functional>
#include <string_view>

namespace memdbg {

/* Called before the first chunk and after every one with the bytes handled so far; false stops the dump. */
using DumpProgress = std::function<bool(uint64_t done)>;

struct DumpResult {
  uint64_t written = 0;    /* bytes in the file */
  uint64_t unreadable = 0; /* of them zeros that stand for memory that could not be read */
  bool cancelled = false;
  std::string error; /* not empty: no file */
};

/* [start, end) into `path` (made or replaced). */
DumpResult dump_range(MemoryAccess &memory, Address start, Address end, const std::string &path,
                      const DumpProgress &progress = {}, size_t chunk_size = 1u << 20);

/* "CUSA08519-libc.prx-0x800000-0x840000.bin": the owner (a title id or a pid), a label when
 * there is one (letters, digits, '.', '_', '-' kept, at most 48), the range. */
std::string dump_file_name(std::string_view owner, std::string_view label, Address start, Address end);

} // namespace memdbg
