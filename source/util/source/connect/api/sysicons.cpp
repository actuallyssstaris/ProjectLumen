/* /api/v1/system/font and /api/v1/system/icons/{name}: the console's own
   icon font and pictures for the site, read at run time from fixed, read-only
   system files (remote_sysicons.hpp), so nothing of Sony's ships with the
   HEN. A name is looked up in the icon sets' tables, never opened. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "remote_sysicons.hpp"

#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

namespace rs = remote_sysicons;

constexpr const char *kCache = "private, max-age=86400";

/* The icon sets' tables, read once; read again while none could be read. */
struct IconSets {
  std::mutex lock;
  bool loaded = false;
  rs::Index index;
};

IconSets &icon_sets() {
  static IconSets sets;
  return sets;
}

bool read_at(int fd, void *out, size_t size, off_t at) {
  auto *p = static_cast<unsigned char *>(out);
  while (size) {
    const ssize_t n = pread(fd, p, size, at);
    if (n <= 0)
      return false;
    p += n;
    at += n;
    size -= static_cast<size_t>(n);
  }
  return true;
}

/* Adds the pictures of icon set @file (kIconSets) to @index; a missing or
   unreadable file adds none. */
void add_file(uint32_t file, rs::Index *index) {
  const int fd = open(rs::kIconSets[file], O_RDONLY);
  if (fd < 0)
    return;
  struct stat st {};
  unsigned char head[rs::kHeaderSize];
  if (fstat(fd, &st) == 0 && read_at(fd, head, sizeof(head), 0)) {
    const size_t end = rs::tables_end(head, sizeof(head));
    if (end && static_cast<uint64_t>(end) <= static_cast<uint64_t>(st.st_size)) {
      std::vector<unsigned char> tables(end);
      if (read_at(fd, tables.data(), end, 0))
        rs::add_icons(tables.data(), end, static_cast<uint64_t>(st.st_size), file, index);
    }
  }
  close(fd);
}

void icon(Request &req, Response &res) {
  std::string name;
  if (!text_param(req, res, "name", &name, rs::kMaxName))
    return;
  if (!rs::valid_name(name)) {
    fail(res, 400, "invalid_name", "An icon name is letters, digits and _.");
    return;
  }
  rs::Span span;
  bool found = false;
  {
    IconSets &sets = icon_sets();
    std::lock_guard<std::mutex> hold(sets.lock);
    if (!sets.loaded) {
      for (uint32_t file = 0; file < rs::kIconSetCount; ++file)
        add_file(file, &sets.index);
      sets.loaded = !sets.index.empty();
    }
    if (const rs::Span *hit = rs::resolve(sets.index, name)) {
      span = *hit;
      found = true;
    }
  }
  std::string body(found ? span.size : 0, '\0');
  const int fd = found ? open(rs::kIconSets[span.file], O_RDONLY) : -1;
  const bool read =
      fd >= 0 && read_at(fd, body.data(), body.size(), static_cast<off_t>(span.offset));
  if (fd >= 0)
    close(fd);
  const char *type = read ? rs::image_type(reinterpret_cast<const unsigned char *>(body.data()),
                                           body.size())
                          : nullptr;
  if (!type) {
    fail(res, 404, "not_found", "No such system icon on this firmware.");
    return;
  }
  res.status = 200;
  res.content_type = type;
  res.headers.emplace_back("Cache-Control", kCache);
  /* opened on its own, an SVG must not run anything on this origin */
  res.headers.emplace_back("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; sandbox");
  res.body = std::move(body);
}

void font(Request &, Response &res) {
  const int fd = open(rs::kFontPath, O_RDONLY);
  struct stat st {};
  std::string body;
  if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 0 &&
      static_cast<uint64_t>(st.st_size) <= rs::kMaxFont) {
    body.resize(static_cast<size_t>(st.st_size));
    if (!read_at(fd, body.data(), body.size(), 0))
      body.clear();
  }
  if (fd >= 0)
    close(fd);
  if (!rs::is_font(reinterpret_cast<const unsigned char *>(body.data()), body.size())) {
    fail(res, 404, "not_found", "This firmware has no system icon font.");
    return;
  }
  res.status = 200;
  res.content_type = "font/ttf";
  res.headers.emplace_back("Cache-Control", kCache);
  res.body = std::move(body);
}

} // namespace

void register_sysicons() {
  route(Method::Get, "/api/v1/system/font", Authed, font);
  route(Method::Get, "/api/v1/system/icons/{name}", Authed, icon);
}

} // namespace web::api
