/* /api/v1/system/font and /api/v1/system/icons/{name}: the console's own
   icon font and pictures for the site, read at run time from fixed, read-only
   system files (remote_sysicons.hpp), so nothing of Sony's ships with the
   HEN. A name is looked up in the icon sets' tables, never opened. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "remote_sysicons.hpp"

#include <algorithm>

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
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

/* ---- round 5 (r5-home API 4): the system's text and glyph fonts ---- */

/* A system font @name opened read-only from the first folder that has it:
   a plain name, no link at the end, its real path inside that folder, a
   regular file of a font's signature up to kMaxSystemFont. -1 else; *status
   says why (404 not there, 413 too large, 415 no font). */
int open_system_font(const std::string &name, struct stat *st, const char **type, int *status) {
  *status = 404;
  for (const char *folder : rs::kFontFolders) {
    const std::string path = std::string(folder) + "/" + name;
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0)
      continue;
    char real[PATH_MAX];
    unsigned char head[12];
    const std::string inside = std::string(folder) + "/";
    if (!realpath(path.c_str(), real) || std::string(real).rfind(inside, 0) != 0 ||
        fstat(fd, st) != 0 || !S_ISREG(st->st_mode)) {
      close(fd);
      continue;
    }
    if (static_cast<uint64_t>(st->st_size) > rs::kMaxSystemFont) {
      close(fd);
      *status = 413;
      return -1;
    }
    *type = read_at(fd, head, sizeof(head), 0) ? rs::font_type(head, sizeof(head)) : nullptr;
    if (!*type) {
      close(fd);
      *status = 415;
      return -1;
    }
    return fd;
  }
  return -1;
}

/* Does the open font map every code point of @has? Only its table
   directory and cmap are read. */
bool font_has(int fd, uint64_t size, const std::vector<uint32_t> &has) {
  unsigned char head[12];
  if (!read_at(fd, head, sizeof(head), 0))
    return false;
  const size_t dir_size = rs::table_dir_size(head, sizeof(head));
  if (!dir_size || dir_size > size || dir_size > 12 + 16 * 256)
    return false;
  std::vector<unsigned char> dir(dir_size);
  uint32_t at = 0, length = 0;
  if (!read_at(fd, dir.data(), dir.size(), 0) ||
      !rs::find_table(dir.data(), dir.size(), "cmap", &at, &length) || !length ||
      length > rs::kMaxCmap || uint64_t(at) + length > size)
    return false;
  std::vector<unsigned char> cmap(length);
  if (!read_at(fd, cmap.data(), cmap.size(), at))
    return false;
  for (const uint32_t code : has)
    if (!rs::cmap_has(cmap.data(), cmap.size(), code))
      return false;
  return true;
}

/* GET /api/v1/system/fonts[?has=efce,efaa] */
void fonts(Request &req, Response &res) {
  std::vector<uint32_t> has;
  const auto q = req.query.find("has");
  if (q != req.query.end() && !rs::parse_has(q->second, &has)) {
    fail(res, 400, "invalid_has", "has= takes up to 16 code points in hex, comma separated.");
    return;
  }
  cJSON *out = cJSON_CreateObject();
  cJSON *list = cJSON_AddArrayToObject(out, "fonts");
  std::vector<std::string> seen;
  for (const char *folder : rs::kFontFolders) {
    DIR *dir = opendir(folder);
    if (!dir)
      continue;
    std::vector<std::string> names;
    while (const dirent *e = readdir(dir))
      if (rs::valid_font_name(e->d_name))
        names.emplace_back(e->d_name);
    closedir(dir);
    std::sort(names.begin(), names.end());
    for (const std::string &name : names) {
      if (std::find(seen.begin(), seen.end(), name) != seen.end() || seen.size() >= 256)
        continue;
      struct stat st {};
      const char *type = nullptr;
      int status = 0;
      const int fd = open_system_font(name, &st, &type, &status);
      if (fd < 0)
        continue;
      const bool take = has.empty() || font_has(fd, static_cast<uint64_t>(st.st_size), has);
      close(fd);
      seen.push_back(name);
      if (!take)
        continue;
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "name", name.c_str());
      cJSON_AddNumberToObject(o, "size", static_cast<double>(st.st_size));
      cJSON_AddStringToObject(o, "type", type);
      cJSON_AddItemToArray(list, o);
    }
  }
  res.headers.emplace_back("Cache-Control", "private, max-age=300");
  ok(res, out);
}

/* GET /api/v1/system/fonts/{name} */
void system_font(Request &req, Response &res) {
  std::string name;
  if (!text_param(req, res, "name", &name, rs::kMaxName))
    return;
  if (!rs::valid_font_name(name)) {
    fail(res, 400, "invalid_name", "A font name is letters, digits, . _ - and ends in .otf or .ttf.");
    return;
  }
  struct stat st {};
  const char *type = nullptr;
  int status = 0;
  const int fd = open_system_font(name, &st, &type, &status);
  if (fd < 0) {
    if (status == 413)
      fail(res, 413, "too_large", "This font is larger than 32 MiB.");
    else if (status == 415)
      fail(res, 415, "bad_type", "This file is not a font.");
    else
      fail(res, 404, "not_found", "No such system font on this console.");
    return;
  }
  res.status = 200;
  res.content_type = type;
  res.headers.emplace_back("Cache-Control", kCache);
  res.headers.emplace_back("X-Content-Type-Options", "nosniff");
  res.file_fd = fd;
  res.file_length = st.st_size;
}

} // namespace

void register_sysicons() {
  route(Method::Get, "/api/v1/system/font", Authed, font);
  route(Method::Get, "/api/v1/system/icons/{name}", Authed, icon);
  route(Method::Get, "/api/v1/system/fonts", Authed, fonts);
  route(Method::Get, "/api/v1/system/fonts/{name}", Authed, system_font);
}

} // namespace web::api
