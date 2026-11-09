#pragma once

/* What a .pkg file says about itself, read from the few small entries at its
 * start: shared by ShellUI (the Aniketos button's "Install packages",
 * home/package_files.cpp) and util (the web's /api/v1/packages), pure and
 * host-tested (util/tests/test_remote_packages.cpp).
 *
 * The plain entries sit in the CNT table: at the start of a PS4 package, and
 * in a PS5 one where the FIH header's little-endian offset at 0x58 says, with
 * the entry offsets counted from there (ps5upload pkg_info.c). The file is
 * untrusted: reads past its end fail, sizes are capped, and what a wild
 * offset finds fails the magic checks. */

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace pkg_meta {

constexpr uint32_t kSfo = 0x1000;       /* param.sfo (PS4) */
constexpr uint32_t kIcon = 0x1200;      /* icon0.png */
constexpr uint32_t kParamJson = 0x2000; /* param.json (PS5) */
constexpr size_t kMaxEntries = 1024;
constexpr size_t kMaxMeta = 256 * 1024;
constexpr size_t kMaxIcon = 1024 * 1024;

constexpr uint32_t be32(const uint8_t *bytes) {
  return static_cast<uint32_t>(bytes[0]) << 24 |
         static_cast<uint32_t>(bytes[1]) << 16 |
         static_cast<uint32_t>(bytes[2]) << 8 | bytes[3];
}
constexpr uint32_t le32(const uint8_t *bytes) {
  return static_cast<uint32_t>(bytes[3]) << 24 |
         static_cast<uint32_t>(bytes[2]) << 16 |
         static_cast<uint32_t>(bytes[1]) << 8 | bytes[0];
}
constexpr uint8_t kCntMagic[] = {0x7F, 'C', 'N', 'T'};
constexpr uint8_t kFihMagic[] = {0x7F, 'F', 'I', 'H'};
static_assert(be32(kCntMagic) == 0x7F434E54, "be32");
static_assert(le32(kCntMagic) == 0x544E437F, "le32");

/* The first 4 bytes of a PS4 or PS5 package. */
inline bool has_magic(const uint8_t *bytes, size_t size) {
  return size >= 4 && (std::memcmp(bytes, kCntMagic, 4) == 0 ||
                       std::memcmp(bytes, kFihMagic, 4) == 0);
}

/* Reads @size bytes at @offset into @out; false when it cannot. */
using ReadAt = std::function<bool(uint64_t offset, void *out, size_t size)>;

inline ReadAt fd_reader(int fd) {
  return [fd](uint64_t offset, void *out, size_t size) {
    return pread(fd, out, size, static_cast<off_t>(offset)) ==
           static_cast<ssize_t>(size);
  };
}

/* The CNT header and the entry table, 0x20 bytes a row. */
struct Table {
  uint8_t head[0x70] = {};
  uint64_t base = 0; /* where the CNT header starts */
  bool ps5 = false;
  std::vector<uint8_t> rows; /* empty: no package */
};

inline Table read_table(const ReadAt &read) {
  Table t;
  if (!read(0, t.head, sizeof(t.head)))
    return t;
  if (be32(t.head) == be32(kFihMagic)) {
    t.ps5 = true;
    t.base = le32(t.head + 0x58) | static_cast<uint64_t>(le32(t.head + 0x5C)) << 32;
    if (!read(t.base, t.head, sizeof(t.head)))
      return t;
  }
  const uint32_t count = be32(t.head + 0x10);
  if (be32(t.head) != be32(kCntMagic) || count > kMaxEntries)
    return t;
  std::vector<uint8_t> rows(count * size_t{0x20});
  if (read(t.base + be32(t.head + 0x18), rows.data(), rows.size()))
    t.rows = std::move(rows);
  return t;
}

/* An entry's bytes; empty if it is missing, over @limit or cut off. */
inline std::vector<uint8_t> entry(const ReadAt &read, const Table &t,
                                  uint32_t id, size_t limit) {
  for (size_t row = 0; row + 0x20 <= t.rows.size(); row += 0x20) {
    if (be32(&t.rows[row]) != id)
      continue;
    const uint32_t size = be32(&t.rows[row + 0x14]);
    if (size == 0 || size > limit)
      return {};
    std::vector<uint8_t> data(size);
    if (!read(t.base + be32(&t.rows[row + 0x10]), data.data(), size))
      return {};
    return data;
  }
  return {};
}

/* The table names entry @id with a size (its bytes are not read). */
inline bool has_entry(const Table &t, uint32_t id) {
  for (size_t row = 0; row + 0x20 <= t.rows.size(); row += 0x20)
    if (be32(&t.rows[row]) == id && be32(&t.rows[row + 0x14]) != 0)
      return true;
  return false;
}

/* "UP9000-PPSA01234_00-..." from the CNT header; "" unless it is 36
   printable ASCII characters with a dash at 6 and an underscore at 16. */
inline std::string content_id(const Table &t) {
  const char *text = reinterpret_cast<const char *>(t.head + 0x40);
  const std::string id(text, strnlen(text, 36));
  if (id.size() != 36 || id[6] != '-' || id[16] != '_')
    return {};
  for (const char c : id)
    if (c < 0x21 || c > 0x7E)
      return {};
  return id;
}

/* PNG files start with these 8 bytes. */
inline bool is_png(const std::vector<uint8_t> &bytes) {
  static const uint8_t kPng[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  return bytes.size() >= sizeof(kPng) &&
         std::memcmp(bytes.data(), kPng, sizeof(kPng)) == 0;
}

/* A path ShellUI may hand to the installer (as ShellUI sees the files): a
   .pkg under /user/data, a USB drive /usb0../usb7 or /mnt/ext0..1, no
   hidden or "." / ".." segments, no control characters. */
inline bool install_path_allowed(std::string_view path) {
  if (path.size() < 6 || path.size() > 1024)
    return false;
  const bool usb = path.size() > 6 && path.compare(0, 4, "/usb") == 0 &&
                   path[4] >= '0' && path[4] <= '7' && path[5] == '/';
  const bool ext = path.compare(0, 8, "/mnt/ext") == 0 && path.size() > 10 &&
                   (path[8] == '0' || path[8] == '1') && path[9] == '/';
  if (!usb && !ext && path.compare(0, 11, "/user/data/") != 0)
    return false;
  for (const char c : path)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F || c == '\\')
      return false;
  if (path.find("/.") != std::string_view::npos ||
      path.find("//") != std::string_view::npos)
    return false;
  const std::string_view tail = path.substr(path.size() - 4);
  return (tail[0] == '.') && (tail[1] == 'p' || tail[1] == 'P') &&
         (tail[2] == 'k' || tail[2] == 'K') && (tail[3] == 'g' || tail[3] == 'G');
}

} // namespace pkg_meta
