/* Memory Debugger: the types every part shares. No PS5 headers here: all of
 * this builds on the host for the tests. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace memdbg {

using Address = uint64_t;

enum class ValueType : uint8_t { I8, U8, I16, U16, I32, U32, I64, U64, F32, F64, Bytes, Utf8, Utf16 };

/* Bytes of one value; 0 for the variable-length kinds (Bytes, Utf8, Utf16). */
constexpr size_t value_size(ValueType type) {
  switch (type) {
  case ValueType::I8: case ValueType::U8: return 1;
  case ValueType::I16: case ValueType::U16: return 2;
  case ValueType::I32: case ValueType::U32: case ValueType::F32: return 4;
  case ValueType::I64: case ValueType::U64: case ValueType::F64: return 8;
  default: return 0;
  }
}

enum Protection : uint32_t {
  kRead = 1, kWrite = 2, kExecute = 4,
  /* not a protection: access/ sets it on graphics memory (slow to read, never game data) */
  kGraphics = 8,
};

/* One mapped range of the process: [start, end). */
struct Region {
  Address start = 0;
  Address end = 0;
  uint32_t protection = 0; /* Protection bits */
  std::string name;        /* "executable", "libc.prx", "anon:..." or empty */
};

struct ProcessInfo {
  int pid = 0;
  std::string name;     /* "eboot.bin" */
  std::string title_id; /* "PPSA15508", empty for system processes */
};

/* The memory of one process. Every call may fail (the process ended, the page
 * is gone): callers never assume a read works. Thread-safe. */
class MemoryAccess {
public:
  virtual ~MemoryAccess() = default;
  virtual bool read(Address address, void *out, size_t size) = 0;
  virtual bool write(Address address, const void *data, size_t size) = 0;
  /* Current map, sorted by start. */
  virtual std::vector<Region> regions() = 0;
};

class ProcessSource {
public:
  virtual ~ProcessSource() = default;
  virtual std::vector<ProcessInfo> list() = 0;
  /* nullptr when the process is gone or cannot be opened. */
  virtual std::unique_ptr<MemoryAccess> open(int pid) = 0;
};

} // namespace memdbg
