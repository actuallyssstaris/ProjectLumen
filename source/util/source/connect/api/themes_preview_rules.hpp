/* Themes r4 (our addition, not ported from ZhiThemes): the pure rules of
   GET /api/v1/themes/preview/file, which hands the Connect editor's Console
   look the pictures Home itself draws (tile icons, background art, the
   firmware's default background). Kept apart from the server so the host
   tests check every refusal (test_themes_layout.cpp). Only an exact path
   Home reported, only below the picture folders after links are followed,
   only picture signatures, at most 16 MiB, read-only. */
#pragma once

#include "connect/http.hpp"
#include "themes_internal.hpp"

#include "cJSON.hpp"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace web::themes::preview {

constexpr unsigned kFileGuards = Authed; /* sign-in, read-only (GET) */
constexpr size_t kMaxPath = 512;
constexpr uint64_t kMaxBytes = 16 * kMiB;

enum class Refusal { None, BadPath, NotFound, Outside, BadType, TooLarge };

/* The folders a reported picture may really be in, as util sees them. */
inline std::vector<std::string> picture_roots() {
  /* /mnt/rnps: the system apps' pack, where Home takes a system tile's icon;
     /user/catalog_downloader: the art Home shows for catalog (store) titles */
  return {"/user/appmeta", "/system_data/priv/appmeta", "/user/app", "/system_ex", "/system",
          "/mnt/rnps", "/user/catalog_downloader", std::string(kDataRoot) + "/covers", std::string(kDataRoot) + "/ShellUI/icons",
          std::string(kDataRoot) + "/web_tiles"};
}

/* absolute, at most kMaxPath, printable, no "." or ".." segment */
inline bool valid_path(std::string_view p) {
  if (p.size() < 2 || p.size() > kMaxPath || p[0] != '/')
    return false;
  for (const char c : p)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
      return false;
  size_t at = 1;
  while (at <= p.size()) {
    const size_t end = std::min(p.find('/', at), p.size());
    const std::string_view seg = p.substr(at, end - at);
    if (seg.empty() || seg == "." || seg == "..")
      return false;
    at = end + 1;
  }
  return true;
}

/* Every picture path of the preview data (themes.layout): each tile's icon
   and bg of every row, and tiles.stock_bg. */
inline std::vector<std::string> reported_paths(const cJSON *layout) {
  std::vector<std::string> out;
  const auto add = [&out](const cJSON *v) {
    if (cJSON_IsString(v) && v->valuestring[0] == '/')
      out.emplace_back(v->valuestring);
  };
  const cJSON *tiles = cJSON_GetObjectItemCaseSensitive(layout, "tiles");
  add(cJSON_GetObjectItemCaseSensitive(tiles, "stock_bg"));
  const cJSON *space = nullptr;
  cJSON_ArrayForEach(space, cJSON_GetObjectItemCaseSensitive(tiles, "spaces")) {
    const cJSON *item = nullptr;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(space, "items")) {
      add(cJSON_GetObjectItemCaseSensitive(item, "icon"));
      add(cJSON_GetObjectItemCaseSensitive(item, "bg"));
    }
  }
  return out;
}

/* A picture's web type from its first bytes, or null. DDS is the
   firmware's texture format (the default background): served as such, the
   page decodes it or falls back. */
inline const char *picture_type(const unsigned char *p, size_t n) {
  if (n >= 8 && std::memcmp(p, "\x89PNG\r\n\x1a\n", 8) == 0)
    return "image/png";
  if (n >= 3 && p[0] == 0xff && p[1] == 0xd8 && p[2] == 0xff)
    return "image/jpeg";
  if (n >= 6 && (std::memcmp(p, "GIF87a", 6) == 0 || std::memcmp(p, "GIF89a", 6) == 0))
    return "image/gif";
  if (n >= 12 && std::memcmp(p, "RIFF", 4) == 0 && std::memcmp(p + 8, "WEBP", 4) == 0)
    return "image/webp";
  if (n >= 4 && std::memcmp(p, "DDS ", 4) == 0)
    return "image/vnd-ms.dds";
  return nullptr;
}

/* 13.42 keeps its textures zstd-packed (bg_*.dds.zst): such a file opens
   with this type and the server unpacks it, serving the result only when
   that is a picture itself. */
inline constexpr const char *kZstdFrame = "application/zstd";
inline bool zstd_frame(const unsigned char *p, size_t n) {
  return n >= 4 && p[0] == 0x28 && p[1] == 0xb5 && p[2] == 0x2f && p[3] == 0xfd;
}

struct Picture {
  int fd = -1; /* the caller closes it (or hands it to the response) */
  const char *type = nullptr;
  long long size = 0;
};

/* Opens @path when its real path (links followed) is inside one of @roots
   (each taken by its own real path), is a regular file of at most @cap
   bytes with a picture signature. */
inline Refusal open_picture(const std::string &path, const std::vector<std::string> &roots,
                            uint64_t cap, Picture *out) {
  if (!valid_path(path))
    return Refusal::BadPath;
  char real[PATH_MAX];
  if (!realpath(path.c_str(), real))
    return Refusal::NotFound;
  bool inside = false;
  for (const std::string &root : roots) {
    char base[PATH_MAX];
    if (!realpath(root.c_str(), base))
      continue;
    const size_t n = std::strlen(base);
    inside = inside || (std::strncmp(real, base, n) == 0 && real[n] == '/');
  }
  if (!inside)
    return Refusal::Outside;
  const int fd = open(real, O_RDONLY | O_NOFOLLOW);
  struct stat st {};
  if (fd < 0)
    return Refusal::NotFound;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    close(fd);
    return Refusal::BadType;
  }
  if (static_cast<uint64_t>(st.st_size) > cap) {
    close(fd);
    return Refusal::TooLarge;
  }
  unsigned char head[12] = {};
  const ssize_t got = pread(fd, head, sizeof(head), 0);
  const char *type = got > 0 ? picture_type(head, static_cast<size_t>(got)) : nullptr;
  if (!type && got > 0 && zstd_frame(head, static_cast<size_t>(got)))
    type = kZstdFrame;
  if (!type) {
    close(fd);
    return Refusal::BadType;
  }
  out->fd = fd;
  out->type = type;
  out->size = static_cast<long long>(st.st_size);
  return Refusal::None;
}

} // namespace web::themes::preview
