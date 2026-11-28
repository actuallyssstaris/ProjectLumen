#pragma once

/* Optional foo.json next to foo.elf:
 *   {"id": "foo", "version": "1.2.0",
 *    "requires": {"bar": ">=1.0 <2"},
 *    "permissions": ["fs.read", "net.http"],
 *    "firmware": {"min": "4.03", "max": "13.60"}}
 */

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace onion::plugin {

struct Version {
  int major = 0, minor = 0, patch = 0;
  auto operator<=>(const Version &) const = default;
};

bool parse_version(std::string_view text, Version *out);
/* Range is space separated: ">=1.2 <2", "^1.2.0", "~1.2", "1.2.3", "*". */
bool version_satisfies(std::string_view version, std::string_view range);

struct Manifest {
  std::string id;
  std::string version;
  std::map<std::string, std::string> requires_;
  std::vector<std::string> permissions;
  uint32_t fw_min = 0; /* 0xMMmm0000, 0 means no limit */
  uint32_t fw_max = 0;
};

/* Empty string on success, otherwise what is wrong. */
std::string parse_manifest(std::string_view json, Manifest *out);
bool known_permission(std::string_view name);
bool firmware_in_range(const Manifest &manifest, uint32_t firmware);

} // namespace onion::plugin
