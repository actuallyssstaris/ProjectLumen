/* A process made of byte vectors, for the host tests of every part. */
#pragma once

#include "memdbg/types.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>

namespace memdbg {

class FakeMemory final : public MemoryAccess {
public:
  /* Adds [start, start + bytes.size()) and returns its bytes for the test to edit. */
  std::vector<uint8_t> &map(Address start, std::vector<uint8_t> bytes,
                            uint32_t protection = kRead | kWrite, std::string name = "") {
    std::lock_guard<std::mutex> lock(mutex_);
    blocks_.push_back({start, std::move(bytes), protection, std::move(name)});
    std::sort(blocks_.begin(), blocks_.end(),
              [](const Block &a, const Block &b) { return a.start < b.start; });
    for (Block &block : blocks_)
      if (block.start == start) return block.bytes;
    return blocks_.back().bytes;
  }
  void unmap(Address start) {
    std::lock_guard<std::mutex> lock(mutex_);
    blocks_.erase(std::remove_if(blocks_.begin(), blocks_.end(),
                                 [start](const Block &b) { return b.start == start; }),
                  blocks_.end());
  }
  bool read(Address address, void *out, size_t size) override {
    std::lock_guard<std::mutex> lock(mutex_);
    reads++;
    const Block *block = find(address, size);
    if (!block || !(block->protection & kRead)) return false;
    std::memcpy(out, block->bytes.data() + (address - block->start), size);
    return true;
  }
  bool write(Address address, const void *data, size_t size) override {
    std::lock_guard<std::mutex> lock(mutex_);
    Block *block = const_cast<Block *>(find(address, size));
    if (!block) return false;
    std::memcpy(block->bytes.data() + (address - block->start), data, size);
    return true;
  }
  std::vector<Region> regions() override {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Region> out;
    for (const Block &block : blocks_)
      out.push_back({block.start, block.start + block.bytes.size(), block.protection, block.name});
    return out;
  }
  size_t reads = 0; /* how many read() calls: tests check a scan does not read byte by byte */

private:
  struct Block {
    Address start;
    std::vector<uint8_t> bytes;
    uint32_t protection;
    std::string name;
  };
  /* A read or write must lie inside one block, as one page run does on the console. */
  const Block *find(Address address, size_t size) const {
    for (const Block &block : blocks_)
      if (address >= block.start && address + size <= block.start + block.bytes.size() &&
          address + size >= address)
        return &block;
    return nullptr;
  }
  std::mutex mutex_;
  std::vector<Block> blocks_;
};

} // namespace memdbg
