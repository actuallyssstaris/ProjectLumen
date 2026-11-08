#include "update/update_signature.hpp"

#include <onion/update_files.h>
#include <onion/update_key.h>

#include <openssl/evp.h>

#include <cstdio>

namespace onion::update {

std::string signed_message(std::string_view version, std::uint64_t size,
                           std::string_view sha256) {
  char text[160];
  const std::string version_text(version);
  const std::string sha_text(sha256);
  const int n = std::snprintf(text, sizeof(text), ONION_UPDATE_SIGNED_FORMAT,
                              version_text.c_str(),
                              static_cast<unsigned long long>(size),
                              sha_text.c_str());
  return n > 0 && static_cast<std::size_t>(n) < sizeof(text) ? text
                                                              : std::string{};
}

bool signature_valid(const std::uint8_t pubkey[32], const Manifest &manifest) {
  std::uint8_t any = 0;
  for (int i = 0; i < 32; ++i)
    any |= pubkey[i];
  // An all-zero key is a point of small order: signatures under it can be
  // forged, so it stands for "no key".
  if (!any || manifest.sig.size() != 88)
    return false;
  unsigned char sig[66]; // EVP_DecodeBlock also writes the "==" padding
  if (EVP_DecodeBlock(sig,
                      reinterpret_cast<const unsigned char *>(manifest.sig.data()),
                      88) != 66)
    return false;
  const std::string message =
      signed_message(manifest.version, manifest.size, manifest.sha256);
  if (message.empty())
    return false;
  EVP_PKEY *key =
      EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, pubkey, 32);
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  const bool ok =
      key && ctx &&
      EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, key) == 1 &&
      EVP_DigestVerify(ctx, sig, 64,
                       reinterpret_cast<const unsigned char *>(message.data()),
                       message.size()) == 1;
  EVP_MD_CTX_free(ctx);
  EVP_PKEY_free(key);
  return ok;
}

bool release_signature_valid(const Manifest &manifest) {
  std::uint8_t key[32];
  return onion_update_parse_pubkey(ONION_UPDATE_PUBKEY_HEX, key) &&
         signature_valid(key, manifest);
}

} // namespace onion::update
