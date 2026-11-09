/* Remote control API, Shell Menu media uploads (/api/v1/shellmenu/media):
   the folders the HEN reads the user's videos, pictures, avatars, game icons,
   particle pictures and fonts from, what each takes, and the first-bytes
   check per file type. Pure, host-tested in util/tests/test_remote_media.cpp.
   Folders are as util sees them (ShellUI reads the same ones under /user). */
#pragma once

#include "connect/payload_rules.hpp"
#include "remote_apps.hpp"

#include <onion/distribution.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace web::media_rules {

constexpr uint64_t kMiB = 1024ull * 1024ull;
constexpr size_t kMaxNameLength = 200;

struct Kind {
  const char *name;
  const char *folder;
  const char *exts[5]; /* lower case, with the dot; nullptr ends early */
  uint64_t max_size;
};

/* Folders and extensions: home_video.cpp, home_picture.cpp, account_avatar.cpp,
   game_icons.cpp, home_particles.cpp, custom_font.hpp. Caps follow what the HEN
   inspects (avatars 8 MiB, game icons 2 MiB). */
constexpr Kind kKinds[] = {
    {"video", ONION_DIST_DATA_ROOT "/ShellUI/videos", {".mp4", ".m4v"}, 4096 * kMiB},
    {"picture", ONION_DIST_DATA_ROOT "/ShellUI/background", {".png", ".jpg", ".jpeg"}, 32 * kMiB},
    {"avatar", ONION_DIST_DATA_ROOT "/ShellUI/avatars", {".gif", ".webp", ".png", ".jpg", ".jpeg"}, 8 * kMiB},
    {"icon", ONION_DIST_DATA_ROOT "/ShellUI/icons", {".gif", ".webp", ".png", ".jpg", ".jpeg"}, 2 * kMiB},
    {"particle", ONION_DIST_DATA_ROOT "/ShellUI/particles", {".png"}, 2 * kMiB},
    {"font", ONION_DIST_DATA_ROOT "/fonts", {".otf", ".ttf"}, 32 * kMiB},
};

inline const Kind *find_kind(std::string_view name) {
  for (const Kind &kind : kKinds)
    if (name == kind.name)
      return &kind;
  return nullptr;
}

/* The kind whose folder is exactly @folder (a Shell Menu "folder" row). */
inline const Kind *kind_for_folder(std::string_view folder) {
  for (const Kind &kind : kKinds)
    if (folder == kind.folder)
      return &kind;
  return nullptr;
}

/* The extension of @name in lower case ("" when none). */
inline std::string extension(std::string_view name) {
  const size_t dot = name.find_last_of('.');
  if (dot == std::string_view::npos)
    return {};
  std::string ext(name.substr(dot));
  for (char &c : ext)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  return ext;
}

inline bool takes(const Kind &kind, std::string_view ext) {
  for (const char *known : kind.exts)
    if (known && ext == known)
      return true;
  return false;
}

/* X-Filename (percent-encoded) -> the file name to save, or "" when refused:
   an extension the kind does not take, a hidden or over-long name, control
   characters. Game icons are named <TITLEID>.<ext> (game_icons.cpp), so their
   stem must be a title id; it is upper-cased like the HEN reads it. */
inline std::string file_name(const Kind &kind, std::string_view raw) {
  std::string name = payload_rules::decoded_file_name(raw);
  if (name.empty() || name.size() > kMaxNameLength || name[0] == '.' ||
      name.find('/') != std::string::npos)
    return {};
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
      return {};
  const std::string ext = extension(name);
  if (!takes(kind, ext) || name.size() == ext.size())
    return {};
  if (std::strcmp(kind.name, "icon") == 0) {
    std::string stem = name.substr(0, name.size() - ext.size());
    for (char &c : stem)
      if (c >= 'a' && c <= 'z')
        c = static_cast<char>(c - 'a' + 'A');
    if (!remote_apps::valid_title_id(stem))
      return {};
    name = stem + ext;
  }
  return name;
}

/* First bytes of a file of each type; @size is what arrived (>= 12 normally). */
inline bool starts(const uint8_t *bytes, size_t size, size_t at, const char *magic,
                   size_t length) {
  return size >= at + length && std::memcmp(bytes + at, magic, length) == 0;
}
inline bool mp4_head(const uint8_t *b, size_t n) { return starts(b, n, 4, "ftyp", 4); }
inline bool png_head(const uint8_t *b, size_t n) { return starts(b, n, 0, "\x89PNG\r\n\x1a\n", 8); }
inline bool jpeg_head(const uint8_t *b, size_t n) { return starts(b, n, 0, "\xff\xd8\xff", 3); }
inline bool gif_head(const uint8_t *b, size_t n) {
  return starts(b, n, 0, "GIF87a", 6) || starts(b, n, 0, "GIF89a", 6);
}
inline bool webp_head(const uint8_t *b, size_t n) {
  return starts(b, n, 0, "RIFF", 4) && starts(b, n, 8, "WEBP", 4);
}
/* TrueType or CFF outlines; either extension may hold either. */
inline bool font_head(const uint8_t *b, size_t n) {
  return starts(b, n, 0, "\x00\x01\x00\x00", 4) || starts(b, n, 0, "OTTO", 4) ||
         starts(b, n, 0, "true", 4);
}

using HeadCheck = bool (*)(const uint8_t *, size_t);

/* The check for a file with extension @ext (from extension()). */
inline HeadCheck head_check(std::string_view ext) {
  if (ext == ".mp4" || ext == ".m4v")
    return mp4_head;
  if (ext == ".png")
    return png_head;
  if (ext == ".jpg" || ext == ".jpeg")
    return jpeg_head;
  if (ext == ".gif")
    return gif_head;
  if (ext == ".webp")
    return webp_head;
  if (ext == ".otf" || ext == ".ttf")
    return font_head;
  return nullptr;
}

/* A font the site may load for a preview: a plain .otf/.ttf name, no path. */
inline bool font_preview_name(std::string_view name) {
  const Kind *font = find_kind("font");
  return !name.empty() && name.size() <= kMaxNameLength && name[0] != '.' &&
         name.find('/') == std::string_view::npos &&
         name.find('\\') == std::string_view::npos &&
         name.find('\0') == std::string_view::npos && takes(*font, extension(name));
}

} // namespace web::media_rules
