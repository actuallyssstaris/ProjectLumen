#include "dump/dump.hpp"
#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <unistd.h>

using namespace memdbg;

namespace {

constexpr size_t kPage = 16 * 1024;

std::string read_file(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/* A region whose second page fails to read, as a reserved page that was never touched does. */
class Holed final : public MemoryAccess {
public:
  explicit Holed(FakeMemory &memory) : memory_(memory) {}
  bool read(Address address, void *out, size_t size) override {
    if (address < 0x30000 + 2 * kPage && address + size > 0x30000 + kPage) return false;
    return memory_.read(address, out, size);
  }
  bool write(Address, const void *, size_t) override { return false; }
  std::vector<Region> regions() override { return memory_.regions(); }

private:
  FakeMemory &memory_;
};

void run() {
  char dir_template[] = "/tmp/memdbg-dumptest-XXXXXX";
  const std::string dir = mkdtemp(dir_template), path = dir + "/out.bin";
  FakeMemory memory;
  std::vector<uint8_t> a(kPage, 0xAA), b(3 * kPage, 0xBB), hidden(kPage, 0xCC);
  a[0] = 1;
  b[2 * kPage] = 2;
  memory.map(0x10000, a, kRead | kWrite, "anon:a");
  memory.map(0x20000, hidden, kWrite, "noread"); /* not readable: zeros, never read */
  memory.map(0x30000, b, kRead, "anon:b");

  /* across a region, a gap, an unreadable region and a region with a bad page; small chunks */
  Holed holed(memory);
  uint64_t last = 0;
  int calls = 0;
  DumpResult result = dump_range(holed, 0x10000 + 0x100, 0x30000 + 3 * kPage, path, [&](uint64_t done) {
    CHECK(done >= last);
    last = done;
    calls++;
    return true;
  }, kPage);
  const uint64_t size = 0x30000 + 3 * kPage - 0x10100;
  CHECK(result.error.empty() && !result.cancelled && result.written == size && last == size && calls > 3);
  /* the gap 0x14000-0x30000 and the bad page */
  CHECK(result.unreadable == (0x30000 - 0x14000) + kPage);
  std::string file = read_file(path);
  CHECK(file.size() == size);
  CHECK(static_cast<uint8_t>(file[0]) == 0xAA && static_cast<uint8_t>(file[kPage - 0x101]) == 0xAA && file[kPage - 0x100] == 0);
  CHECK(file[0x20000 - 0x10100] == 0); /* the unreadable region's 0xCC never reaches the file */
  const size_t at_b = 0x30000 - 0x10100;
  CHECK(static_cast<uint8_t>(file[at_b]) == 0xBB && file[at_b + kPage] == 0 && file[at_b + 2 * kPage - 1] == 0 &&
        file[at_b + 2 * kPage] == 2 && static_cast<uint8_t>(file[size - 1]) == 0xBB);

  /* one big chunk gives the same file */
  result = dump_range(holed, 0x10000 + 0x100, 0x30000 + 3 * kPage, path);
  CHECK(result.written == size && read_file(path) == file);
  /* a range inside one region, not page aligned */
  result = dump_range(memory, 0x10001, 0x10004, path);
  CHECK(result.written == 3 && result.unreadable == 0 && read_file(path) == "\xAA\xAA\xAA");
  /* nothing mapped at all: zeros */
  result = dump_range(memory, 0x90000, 0x90010, path);
  CHECK(result.written == 16 && result.unreadable == 16 && read_file(path) == std::string(16, '\0'));

  /* cancelled half way, and before the first chunk: no file */
  result = dump_range(memory, 0x30000, 0x30000 + 3 * kPage, path, [](uint64_t done) { return done < kPage; }, kPage);
  CHECK(result.cancelled && result.written == 0 && access(path.c_str(), F_OK) != 0);
  result = dump_range(memory, 0x30000, 0x30000 + 3 * kPage, path, [](uint64_t) { return false; });
  CHECK(result.cancelled && access(path.c_str(), F_OK) != 0);
  /* errors: an empty range, a folder that is not there */
  CHECK(!dump_range(memory, 0x10000, 0x10000, path).error.empty() && access(path.c_str(), F_OK) != 0);
  CHECK(!dump_range(memory, 0x10000, 0x10010, dir + "/none/out.bin").error.empty());

  CHECK(dump_file_name("CUSA08519", "libc.prx", 0x800000, 0x840000) == "CUSA08519-libc.prx-0x800000-0x840000.bin");
  CHECK(dump_file_name("", "", 0, 16) == "memory-0x0-0x10.bin");
  CHECK(dump_file_name("pid 9/..", "../../etc/passwd", 1, 2) == "pid_9_..-_._.._etc_passwd-0x1-0x2.bin");
  CHECK(dump_file_name("..", ".", 1, 2) == "memory-0x1-0x2.bin");
  CHECK(dump_file_name("a", std::string(100, 'x'), 1, 2) == "a-" + std::string(48, 'x') + "-0x1-0x2.bin");
  rmdir(dir.c_str());
}

} // namespace

TEST_MAIN({ run(); })
