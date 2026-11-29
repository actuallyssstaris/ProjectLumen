#pragma once

#include <onion/distribution.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace onion::update {

inline constexpr std::size_t kMaxManifestBytes = 64 * 1024;
inline constexpr std::uint64_t kMaxUpdateBytes = 64ull * 1024ull * 1024ull;
inline constexpr std::size_t kMaxVersionLength = 32;
inline constexpr std::size_t kMaxSummaryLength = 300;
inline constexpr std::size_t kMaxPublishedAtLength = 40;

inline constexpr std::string_view kStableChannel = "stable";
inline constexpr std::string_view kDevChannel = "dev";

// Releases live on GitHub. The API names the latest release and its
// update.json asset.
// Both come from <onion/distribution.h>; an empty ONION_DIST_REPO turns the
// update check off.
inline constexpr std::string_view kUpdateHost = ONION_DIST_FORGE_HOST;
inline constexpr std::string_view kUpdateApiHost = ONION_DIST_API_HOST;
inline constexpr std::string_view kLatestReleaseUrl = ONION_DIST_RELEASES_API;
inline constexpr std::string_view kDevReleaseUrl = ONION_DIST_DEV_RELEASE_API;
inline constexpr bool kUpdatesConfigured = sizeof(ONION_DIST_REPO) > 1;
inline constexpr std::string_view kManifestAssetName = "update.json";
inline constexpr std::size_t kMaxReleaseBytes = 256 * 1024;

struct Manifest {
  std::string version;
  std::string tag;
  std::string channel;
  std::string published_at;
  std::string url;
  std::string sha256;
  std::string summary;
  // Base64 Ed25519 signature of "Lumen|version|size|sha256"; util
  // checks it (update_signature.hpp), parse_manifest() only its form.
  std::string sig;
  std::uint64_t size = 0;
};

struct ReleaseResult {
  bool ok = false;
  std::string manifest_url;
  std::string error;
};

struct ParseResult {
  bool ok = false;
  Manifest manifest;
  std::string error;
};

bool valid_channel(std::string_view channel);
std::string_view latest_release_url(std::string_view channel);

bool valid_version(std::string_view version);
std::string normalize_version(std::string_view version);
bool development_version(std::string_view version);

bool update_host_url(std::string_view url);
bool valid_manifest_url(std::string_view url);
bool valid_sha256(std::string_view sha256);
// 88 base64 characters: a 64-byte signature.
bool valid_signature_text(std::string_view sig);

ReleaseResult parse_latest_release(std::string_view body);
ParseResult parse_manifest(std::string_view body);
ParseResult load_manifest_text(std::string_view body);

bool manifest_newer(std::string_view installed,
                    const Manifest &manifest);

std::string installed_version();

} // namespace onion::update
