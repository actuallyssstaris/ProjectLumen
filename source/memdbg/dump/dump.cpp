#include "dump/dump.hpp"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace memdbg {
namespace {

constexpr size_t kPage = 16 * 1024; /* a failed chunk is read again in pieces of this size */

bool write_all(int fd, const uint8_t *data, size_t size) {
  while (size) {
    const ssize_t put = ::write(fd, data, size);
    if (put < 0 && errno == EINTR) continue;
    if (put <= 0) return false;
    data += put;
    size -= static_cast<size_t>(put);
  }
  return true;
}

std::string clean(std::string_view text, size_t most) {
  std::string out;
  for (const char c : text.substr(0, most))
    out += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
                   c == '-' ? c : '_';
  /* never ".", ".." or a hidden file */
  return out.find_first_not_of('.') == std::string::npos ? "" : out[0] == '.' ? "_" + out.substr(1) : out;
}

} // namespace

DumpResult dump_range(MemoryAccess &memory, Address start, Address end, const std::string &path,
                      const DumpProgress &progress, size_t chunk_size) {
  DumpResult result;
  if (start >= end) {
    result.error = "the range is empty";
    return result;
  }
  chunk_size = std::max(chunk_size / kPage, size_t{1}) * kPage;
  /* the map once: gaps and unreadable regions become zeros without a read each */
  std::vector<Region> regions = memory.regions();
  std::erase_if(regions, [&](const Region &region) {
    return !(region.protection & kRead) || region.end <= start || region.start >= end;
  });
  const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    result.error = std::string("the file cannot be made: ") + std::strerror(errno);
    return result;
  }
  std::vector<uint8_t> buffer(chunk_size);
  size_t region = 0;
  Address at = start;
  while (at < end && result.error.empty()) {
    if (progress && !progress(result.written)) {
      result.cancelled = true;
      break;
    }
    while (region < regions.size() && regions[region].end <= at) region++;
    const bool mapped = region < regions.size() && regions[region].start <= at;
    /* one piece: inside a region, or the gap before the next one */
    const Address limit = mapped ? std::min(regions[region].end, end)
                                 : region < regions.size() ? std::min(regions[region].start, end) : end;
    const size_t size = static_cast<size_t>(std::min<uint64_t>(limit - at, chunk_size));
    if (!mapped) {
      std::memset(buffer.data(), 0, size);
      result.unreadable += size;
    } else if (!memory.read(at, buffer.data(), size)) {
      /* a page in it is not there: page by page, zeros for those that fail */
      for (size_t done = 0; done < size; done += kPage) {
        const size_t piece = std::min(kPage, size - done);
        if (memory.read(at + done, buffer.data() + done, piece)) continue;
        std::memset(buffer.data() + done, 0, piece);
        result.unreadable += piece;
      }
    }
    if (!write_all(fd, buffer.data(), size)) {
      result.error = std::string("writing the file failed: ") + std::strerror(errno);
      break;
    }
    at += size;
    result.written += size;
  }
  ::close(fd);
  if (progress && !result.cancelled && result.error.empty()) progress(result.written);
  if (result.cancelled || !result.error.empty()) {
    ::unlink(path.c_str());
    result.written = 0;
  }
  return result;
}

std::string dump_file_name(std::string_view owner, std::string_view label, Address start, Address end) {
  std::string name = clean(owner, 32);
  if (name.empty()) name = "memory";
  const std::string tag = clean(label, 48);
  if (!tag.empty()) name += "-" + tag;
  char range[48];
  std::snprintf(range, sizeof(range), "-0x%" PRIx64 "-0x%" PRIx64 ".bin", start, end);
  return name + range;
}

} // namespace memdbg
