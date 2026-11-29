/* Remote control API: the Toolbox's payload rules as pure functions, so the
   web follows them exactly and the host tests can check them. */
#pragma once

#include <onion/payload_catalog_policy.hpp>
#include <onion/payload_config.h>
#include <onion/payload_identity.h>
#include <onion/plugin_folder.hpp>

#include "remote_apps.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace web::payload_rules {

constexpr uint64_t kMaxUpload = 64ull * 1024ull * 1024ull; /* like plugins */
constexpr uint64_t kMaxModule = 16ull * 1024ull * 1024ull; /* .sprx/.prx */
constexpr size_t kHeaderBytes = 20; /* ident + e_type + e_machine */

/* "p" + 16 lower-case hex digits: the identity every HEN part uses. */
inline bool valid_id(std::string_view id) {
  if (id.size() != ONION_PAYLOAD_IDENTITY_SIZE - 1 || id[0] != 'p')
    return false;
  return std::all_of(id.begin() + 1, id.end(), [](char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
  });
}

/* Autostart load order -> priorities, first loads first: 999, 989, 979, ...
   (onpress_payload_center.cpp save_order). */
inline int priority_for_rank(size_t rank) {
  const long p = ONION_PAYLOAD_PRIORITY_MAX - static_cast<long>(rank) * 10;
  return p < 0 ? 0 : static_cast<int>(p);
}

/* A new order must name every autostart payload exactly once. */
inline bool valid_order(const std::vector<std::string> &ids,
                        const std::vector<std::string> &enabled) {
  if (ids.size() != enabled.size())
    return false;
  std::vector<std::string> a = ids, b = enabled;
  std::sort(a.begin(), a.end());
  std::sort(b.begin(), b.end());
  return std::adjacent_find(a.begin(), a.end()) == a.end() && a == b;
}

/* Enabling appends the payload last, after the enabled ones in their current
   order (onpress_payloads.cpp shellui_payload_set_autostart). */
inline std::vector<std::string> order_with(std::vector<std::string> enabled,
                                           const std::string &id) {
  enabled.erase(std::remove(enabled.begin(), enabled.end(), id), enabled.end());
  enabled.push_back(id);
  return enabled;
}

inline bool valid_delay(long seconds) {
  return seconds >= 0 && seconds <= ONION_PAYLOAD_DELAY_MAX;
}

inline int hex_value(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

/* X-Filename as the page sent it (percent-encoded) -> the bare file name. */
inline std::string decoded_file_name(std::string_view raw) {
  std::string name;
  for (size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] == '%' && i + 2 < raw.size() && hex_value(raw[i + 1]) >= 0 &&
        hex_value(raw[i + 2]) >= 0) {
      name.push_back(static_cast<char>(hex_value(raw[i + 1]) * 16 +
                                       hex_value(raw[i + 2])));
      i += 2;
    } else {
      name.push_back(raw[i]);
    }
  }
  const size_t slash = name.find_last_of("/\\");
  if (slash != std::string::npos)
    name.erase(0, slash + 1);
  return name;
}

/* X-Filename (percent-encoded by the page) -> "<slug>.elf", or "" when the
   name is refused: not .elf, the hidden staging pattern p<16hex>, or an
   elfldr (autostart skips those, and a loader belongs to the HEN). */
inline std::string upload_name(std::string_view raw) {
  const std::string name = decoded_file_name(raw);
  if (name.size() < 5 || name.size() > onion::payload_catalog::kMaxNameLength)
    return {};
  const std::string lower = onion::payload_catalog::ascii_lower(name);
  const bool plugin = lower.size() > 7 && lower.compare(lower.size() - 7, 7, ".plugin") == 0;
  if (!plugin && lower.compare(lower.size() - 4, 4, ".elf") != 0)
    return {};
  const std::string ext = plugin ? ".plugin" : ".elf";
  const std::string stem = name.substr(0, name.size() - ext.size());
  if (stem.empty() || onion::payload_catalog::trim(stem).empty())
    return {};
  const std::string slug = onion::payload_catalog::slug(stem);
  if (valid_id(slug) || !onion::payload_catalog::autostart_allowed(slug))
    return {};
  return slug + ext;
}

/* A file for the plugin folders: the decoded name as the daemon takes it
   (onion/plugin_folder.hpp plugin_kind: .sprx/.prx loaded into the game, .elf
   started beside it), at most 128 bytes, no elfldr (a loader belongs to the
   HEN); "" refused. */
inline std::string module_name(std::string_view raw) {
  const std::string name = decoded_file_name(raw);
  onion::pluginloader::Kind kind{};
  if (name.size() > 128 || !onion::pluginloader::plugin_kind(name, &kind) ||
      (kind == onion::pluginloader::Kind::Elf &&
       !onion::payload_catalog::autostart_allowed(name)))
    return {};
  return name;
}

/* The size cap of a plugin folder file: modules 16 MiB, ELFs like payloads. */
inline uint64_t module_max_size(std::string_view name) {
  onion::pluginloader::Kind kind{};
  return onion::pluginloader::plugin_kind(name, &kind) &&
                 kind == onion::pluginloader::Kind::Elf
             ? kMaxUpload
             : kMaxModule;
}

/* X-Title-Id -> the plugin folder: "" or "all" = every game ("all"), else a
   title id exactly as the apps list gives it (remote_apps::valid_title_id:
   4 capital letters + 5 digits, no NPXS; lower case is upper-cased). A subset
   of what the daemon's folders take (9 letters/digits); "" refused. */
inline std::string title_folder(std::string_view raw) {
  std::string title(raw);
  for (char &c : title)
    if (c >= 'a' && c <= 'z')
      c = static_cast<char>(c - 'a' + 'A');
  if (title.empty() || title == "ALL")
    return std::string(onion::pluginloader::kAllFolder);
  return remote_apps::valid_title_id(title) ? title : std::string();
}

/* First bytes of an upload: nullptr when it is an x86-64 little-endian ELF64,
   else the API error code. */
inline const char *elf_header_error(const uint8_t *h, size_t n) {
  if (n < kHeaderBytes || !onion::payload_catalog::has_elf_header(h, n))
    return "not_elf64";
  if ((h[18] | (h[19] << 8)) != 0x3E) /* e_machine: EM_X86_64 */
    return "not_x86_64";
  return nullptr;
}

/* Finds a text tag in a byte stream fed in pieces, also across two pieces
   (payload_autostart.c is_hen_copy, streaming). */
class TagScanner {
public:
  explicit TagScanner(std::string tag) : tag_(std::move(tag)) {}
  bool feed(const void *data, size_t n) {
    if (found_ || tag_.empty())
      return found_;
    carry_.append(static_cast<const char *>(data), n);
    found_ = carry_.find(tag_) != std::string::npos;
    if (carry_.size() >= tag_.size())
      carry_.erase(0, carry_.size() - (tag_.size() - 1));
    return found_;
  }
  bool found() const { return found_; }

private:
  std::string tag_, carry_;
  bool found_ = false;
};

/* Where a tail of @max bytes of a @size byte file starts. */
inline uint64_t tail_offset(uint64_t size, uint64_t max) {
  return size > max ? size - max : 0;
}

} // namespace web::payload_rules
