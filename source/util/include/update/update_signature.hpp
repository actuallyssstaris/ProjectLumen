#pragma once

#include <onion/update_manifest.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace onion::update {

// "AniketosHEN|<version>|<size>|<sha256>": what a release signs
// (scripts/release_hen.sh, tools/sign_update.py).
std::string signed_message(std::string_view version, std::uint64_t size,
                           std::string_view sha256);

// True when @manifest.sig is the Ed25519 signature of its signed_message()
// under @pubkey. An all-zero key rejects everything.
bool signature_valid(const std::uint8_t pubkey[32], const Manifest &manifest);

// signature_valid() under the key this build trusts (<onion/update_key.h>).
bool release_signature_valid(const Manifest &manifest);

} // namespace onion::update
