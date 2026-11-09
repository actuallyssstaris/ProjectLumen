/* Remote control API, the console's look (/api/v1/console/look, /account):
   which files ShellUI may name for the web to read, and HTTP Range requests
   for them. Pure, host-tested in util/tests/test_remote_look.cpp. */
#pragma once

#include "connect/media_rules.hpp"

#include <onion/distribution.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace web::look_rules {

/* What a path is read for; each takes its own folders only. */
enum class Use { Background, Particle, Avatar };

/* ShellUI names its files as it sees them: /user/data/... is util's /data/... */
inline std::string util_path(std::string_view shellui_path) {
  constexpr std::string_view kUser = "/user/";
  if (shellui_path.substr(0, kUser.size()) == kUser)
    shellui_path.remove_prefix(kUser.size() - 1);
  return std::string(shellui_path);
}

inline bool starts_with(std::string_view text, std::string_view prefix) {
  return text.substr(0, prefix.size()) == prefix;
}

/* The rest of @path after @folder + "/": one plain file name, else "". */
inline std::string_view file_in(std::string_view path, std::string_view folder) {
  if (!starts_with(path, folder) || path.size() <= folder.size() + 1 ||
      path[folder.size()] != '/')
    return {};
  const std::string_view name = path.substr(folder.size() + 1);
  if (name[0] == '.' || name.find('/') != std::string_view::npos)
    return {};
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
      return {};
  return name;
}

inline bool kind_file(std::string_view path, const char *kind_name) {
  const media_rules::Kind *kind = media_rules::find_kind(kind_name);
  const std::string_view name = file_in(path, kind->folder);
  return !name.empty() && media_rules::takes(*kind, media_rules::extension(name));
}

/* The system's own picture of a user: <profile cache>/0x<8 hex>/avatar.png
   (Sce.Vsh.ProfileCache FileCommonUtility.GetCacheDirectory). */
inline bool profile_picture(std::string_view path) {
  constexpr std::string_view kCache = "/system_data/priv/cache/profile/0x";
  constexpr std::string_view kFile = "/avatar.png";
  if (!starts_with(path, kCache) || path.size() != kCache.size() + 8 + kFile.size() ||
      path.substr(kCache.size() + 8) != kFile)
    return false;
  for (const char c : path.substr(kCache.size(), 8))
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
      return false;
  return true;
}

/* @path (util's view) is one the HEN reads for @use: the video/picture
   folders (and the USB video folders), the particle pictures (and the
   built-in ones), the avatars folder or the system's profile picture.
   Never anything a client named. */
inline bool allowed(std::string_view path, Use use) {
  switch (use) {
  case Use::Background: {
    if (kind_file(path, "video") || kind_file(path, "picture"))
      return true;
    /* /mnt/usb<n>/<dist>/videos (home_video.cpp kUsbVideoDirectory) */
    constexpr std::string_view kUsb = "/mnt/usb";
    constexpr std::string_view kRest = "/" ONION_DIST_DIR_NAME "/videos";
    if (!starts_with(path, kUsb) || path.size() < kUsb.size() + 1 ||
        path[kUsb.size()] < '0' || path[kUsb.size()] > '7')
      return false;
    const std::string_view folder = path.substr(0, kUsb.size() + 1 + kRest.size());
    if (folder.substr(kUsb.size() + 1) != kRest)
      return false;
    const std::string_view name = file_in(path, folder);
    return !name.empty() &&
           media_rules::takes(*media_rules::find_kind("video"), media_rules::extension(name));
  }
  case Use::Particle: {
    const std::string_view builtin =
        file_in(path, ONION_DIST_DATA_ROOT "/ShellUI/particles/builtin");
    return kind_file(path, "particle") ||
           (!builtin.empty() && media_rules::extension(builtin) == ".png");
  }
  case Use::Avatar:
    return kind_file(path, "avatar") || profile_picture(path);
  }
  return false;
}

/* @name as one URL path segment: unreserved characters kept, the rest %XX. */
inline std::string url_segment(std::string_view name) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (const char c : name) {
    const unsigned char u = static_cast<unsigned char>(c);
    if ((u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9') ||
        u == '-' || u == '.' || u == '_' || u == '~') {
      out += c;
    } else {
      out += '%';
      out += kHex[u >> 4];
      out += kHex[u & 15];
    }
  }
  return out;
}

/* Content-Type by extension ("" = not served). */
inline const char *media_type(std::string_view path) {
  const std::string ext = media_rules::extension(path);
  if (ext == ".mp4" || ext == ".m4v")
    return "video/mp4";
  if (ext == ".png")
    return "image/png";
  if (ext == ".jpg" || ext == ".jpeg")
    return "image/jpeg";
  if (ext == ".gif")
    return "image/gif";
  if (ext == ".webp")
    return "image/webp";
  return "";
}

/* A Range header against a file of @size bytes. Whole: no header (200).
   Part: one satisfiable byte range, [first, last] (206). Unsatisfiable: a
   malformed header, another unit, several ranges, or a range past the end
   (416). */
enum class Range { Whole, Part, Unsatisfiable };

inline bool digits(std::string_view text, long long *out) {
  if (text.empty() || text.size() > 18)
    return false;
  long long value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9')
      return false;
    value = value * 10 + (c - '0');
  }
  *out = value;
  return true;
}

inline Range parse_range(std::string_view header, long long size, long long *first,
                         long long *last) {
  if (header.empty())
    return Range::Whole;
  constexpr std::string_view kUnit = "bytes=";
  if (!starts_with(header, kUnit))
    return Range::Unsatisfiable;
  std::string_view spec = header.substr(kUnit.size());
  while (!spec.empty() && spec.back() == ' ')
    spec.remove_suffix(1);
  const size_t dash = spec.find('-');
  if (dash == std::string_view::npos || spec.find(',') != std::string_view::npos)
    return Range::Unsatisfiable;
  const std::string_view from = spec.substr(0, dash), to = spec.substr(dash + 1);
  long long a = 0, b = 0;
  if (from.empty()) { /* bytes=-n: the last n bytes */
    if (!digits(to, &b) || b == 0 || size <= 0)
      return Range::Unsatisfiable;
    *first = b >= size ? 0 : size - b;
    *last = size - 1;
    return Range::Part;
  }
  if (!digits(from, &a) || a >= size)
    return Range::Unsatisfiable;
  if (to.empty()) { /* bytes=a- */
    *first = a;
    *last = size - 1;
    return Range::Part;
  }
  if (!digits(to, &b) || b < a)
    return Range::Unsatisfiable;
  *first = a;
  *last = b >= size ? size - 1 : b;
  return Range::Part;
}

} // namespace web::look_rules
