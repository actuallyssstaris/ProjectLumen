/* Remote control API, packages (/api/v1/packages) and game images
   (/api/v1/images): the pure rules, host-tested in
   util/tests/test_remote_packages.cpp. Paths here are as util sees them
   (/data, /mnt/usbN), the installer's view too. */
#pragma once

#include "connect/payload_rules.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace web::package_rules {

/* Uploads and downloads leave this much free on top of the file: the
   installer copies a package from /data/pkg into the system's own storage. */
constexpr uint64_t kFreeSpaceMargin = 1024ull * 1024ull * 1024ull;
constexpr size_t kMaxNameLength = 200;

constexpr uint64_t fnv1a64(std::string_view text) {
  uint64_t h = 1469598103934665603ull;
  for (const char c : text) {
    h ^= static_cast<uint8_t>(c);
    h *= 1099511628211ull;
  }
  return h;
}

/* ShadowMountPlus names an image's mount point with this (sm_hash.h). */
constexpr uint32_t fnv1a32(std::string_view text) {
  uint32_t h = 2166136261u;
  for (const char c : text) {
    h ^= static_cast<uint8_t>(c);
    h *= 16777619u;
  }
  return h;
}

/* A file's id on the web: 16 lower-case hex digits of its path's FNV-1a 64.
   Only ever looked up in a fresh listing, never turned back into a path. */
inline std::string file_id(std::string_view path) {
  static constexpr char kHex[] = "0123456789abcdef";
  const uint64_t h = fnv1a64(path);
  std::string id(16, '0');
  for (int i = 0; i < 16; ++i)
    id[static_cast<size_t>(i)] = kHex[(h >> (60 - 4 * i)) & 0xF];
  return id;
}

inline bool valid_file_id(std::string_view id) {
  if (id.size() != 16)
    return false;
  for (const char c : id)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  return true;
}

inline bool ends_with_nocase(std::string_view text, std::string_view tail) {
  if (text.size() < tail.size())
    return false;
  for (size_t i = 0; i < tail.size(); ++i) {
    char c = text[text.size() - tail.size() + i];
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
    if (c != tail[i])
      return false;
  }
  return true;
}

/* The image kinds ShadowMountPlus mounts (sm_image.c detect_image_fs_type):
   "ufs" (.ffpkg), "exfat" (.exfat), "pfs" (.ffpfs); "" for anything else. */
inline const char *image_type(std::string_view name) {
  if (ends_with_nocase(name, ".ffpkg"))
    return "ufs";
  if (ends_with_nocase(name, ".exfat"))
    return "exfat";
  if (ends_with_nocase(name, ".ffpfs"))
    return "pfs";
  return "";
}

/* A bare file name the console may save: not hidden, no control characters,
   no slashes (decoded_file_name keeps only the last segment), at most
   kMaxNameLength bytes; "" refused. */
inline std::string safe_name(std::string name) {
  if (name.empty() || name.size() > kMaxNameLength || name[0] == '.')
    return {};
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F || c == '/' ||
        c == '\\' || c == ':')
      return {};
  return name;
}

/* X-Filename (percent-encoded) of a package upload -> the name, "" refused. */
inline std::string package_name(std::string_view raw) {
  std::string name = safe_name(web::payload_rules::decoded_file_name(raw));
  return name.size() > 4 && ends_with_nocase(name, ".pkg") ? name : std::string();
}

/* X-Filename of an image upload -> the name, "" refused. */
inline std::string image_name(std::string_view raw) {
  std::string name = safe_name(web::payload_rules::decoded_file_name(raw));
  const size_t dot = name.find_last_of('.');
  return dot != std::string::npos && dot > 0 && *image_type(name) ? name
                                                                   : std::string();
}

/* An http(s) URL the console may download from: scheme, a host, no spaces
   or control characters, at most 2048 bytes. */
inline bool url_allowed(std::string_view url) {
  if (url.size() > 2048)
    return false;
  size_t host = 0;
  if (url.compare(0, 8, "https://") == 0)
    host = 8;
  else if (url.compare(0, 7, "http://") == 0)
    host = 7;
  else
    return false;
  if (host >= url.size() || url[host] == '/' || url[host] == ':' ||
      url[host] == '@')
    return false;
  for (const char c : url)
    if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F)
      return false;
  return true;
}

/* The file name a download is saved as: the URL's last path segment when
   that is a good .pkg name, else "download-<id>.pkg". */
inline std::string url_package_name(std::string_view url) {
  std::string_view path = url.substr(0, url.find_first_of("?#"));
  const size_t scheme = path.find("://");
  path = scheme == std::string_view::npos ? path : path.substr(scheme + 3);
  const size_t slash = path.find_last_of('/');
  const std::string name =
      slash == std::string_view::npos ? std::string() : package_name(path.substr(slash + 1));
  return name.empty() ? "download-" + file_id(url).substr(0, 8) + ".pkg" : name;
}

/* /data/... -> /user/data/..., /mnt/usbN/... -> /usbN/...: the same file as
   ShellUI sees it (package_files.hpp); other paths stay. */
inline std::string shellui_path(const std::string &path) {
  if (path.compare(0, 6, "/data/") == 0)
    return "/user" + path;
  if (path.size() > 10 && path.compare(0, 8, "/mnt/usb") == 0 && path[9] == '/')
    return path.substr(4);
  return path;
}

/* Where a path is: "internal", "usb0".."usb7", "ext0"/"ext1". */
inline std::string location(std::string_view path) {
  if (path.compare(0, 8, "/mnt/usb") == 0 && path.size() > 8)
    return "usb" + std::string(1, path[8]);
  if (path.compare(0, 8, "/mnt/ext") == 0 && path.size() > 8)
    return "ext" + std::string(1, path[8]);
  return "internal";
}

/* ---- ShadowMountPlus (/data/shadowmount/config.ini, sm_config_mount.c) --- */

struct SmpConfig {
  std::vector<std::string> roots; /* scan roots, in order */
  unsigned depth = 1;             /* 1: images in a root; 2: one folder down too */
};

inline std::vector<std::string> smp_default_roots() {
  std::vector<std::string> roots = {"/data/homebrew", "/data/etaHEN/games"};
  for (const char *ext : {"/mnt/ext0", "/mnt/ext1"}) {
    roots.push_back(std::string(ext) + "/homebrew");
    roots.push_back(std::string(ext) + "/etaHEN/games");
  }
  for (int i = 0; i < 8; ++i)
    roots.push_back("/mnt/usb" + std::to_string(i) + "/homebrew");
  for (int i = 0; i < 8; ++i)
    roots.push_back("/mnt/usb" + std::to_string(i) + "/etaHEN/games");
  for (int i = 0; i < 8; ++i)
    roots.push_back("/mnt/usb" + std::to_string(i));
  roots.push_back("/mnt/ext0");
  roots.push_back("/mnt/ext1");
  return roots;
}

inline std::string trim(std::string_view text) {
  const size_t start = text.find_first_not_of(" \t\r\n");
  if (start == std::string_view::npos)
    return {};
  const size_t end = text.find_last_not_of(" \t\r\n");
  return std::string(text.substr(start, end - start + 1));
}

/* The scan roots and depth of a config.ini text ("" = no file: defaults).
   Any scanpath= replaces the default list; recursive_scan=1 forces depth 2. */
inline SmpConfig smp_config(std::string_view text) {
  SmpConfig cfg;
  bool recursive = false;
  while (!text.empty()) {
    const size_t nl = text.find('\n');
    const std::string line = trim(text.substr(0, nl));
    text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
    const size_t eq = line.find('=');
    if (line.empty() || line[0] == '#' || line[0] == ';' || eq == std::string::npos)
      continue;
    const std::string key = trim(std::string_view(line).substr(0, eq));
    std::string value = trim(std::string_view(line).substr(eq + 1));
    if (key == "scanpath") {
      while (value.size() > 1 && value.back() == '/')
        value.pop_back();
      if (value.size() > 1 && value[0] == '/' && value.find("/..") == std::string::npos)
        cfg.roots.push_back(value);
    } else if (key == "scan_depth") {
      if (value == "1" || value == "2")
        cfg.depth = static_cast<unsigned>(value[0] - '0');
    } else if (key == "recursive_scan") {
      recursive = value == "1";
    }
  }
  if (recursive)
    cfg.depth = 2;
  if (cfg.roots.empty())
    cfg.roots = smp_default_roots();
  return cfg;
}

/* Where ShadowMountPlus mounts an image (sm_image.c build_image_mount_point):
   /mnt/shadowmnt/<name without extension>_<fnv1a32(path) %08x>. */
inline std::string smp_mount_point(const std::string &path) {
  static constexpr char kHex[] = "0123456789abcdef";
  const std::string file = path.substr(path.find_last_of('/') + 1);
  const size_t dot = file.find_last_of('.');
  std::string name = dot == std::string::npos ? file : file.substr(0, dot);
  if (name.size() > 1023 - 9)
    name.resize(1023 - 9);
  const uint32_t h = fnv1a32(path);
  name += '_';
  for (int i = 0; i < 8; ++i)
    name += kHex[(h >> (28 - 4 * i)) & 0xF];
  return "/mnt/shadowmnt/" + name;
}

/* The internal scan root uploads go to: the first under /data/, else
   /data/homebrew (a default root, made on first use). */
inline std::string smp_upload_root(const SmpConfig &cfg) {
  for (const std::string &root : cfg.roots)
    if (root.compare(0, 6, "/data/") == 0)
      return root;
  return "/data/homebrew";
}

} // namespace web::package_rules
