/* A throwaway Ed25519 key for the update signature tests (OpenSSL). Made in
 * memory at every run: no key file is kept anywhere. */
#pragma once

#include <openssl/evp.h>

#include <cstdint>
#include <string>

struct TestSigner {
  EVP_PKEY *key = nullptr;
  std::uint8_t pub[32] = {};

  TestSigner() {
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
    if (ctx && EVP_PKEY_keygen_init(ctx) == 1)
      EVP_PKEY_keygen(ctx, &key);
    EVP_PKEY_CTX_free(ctx);
    std::size_t length = sizeof(pub);
    if (key)
      EVP_PKEY_get_raw_public_key(key, pub, &length);
  }
  ~TestSigner() { EVP_PKEY_free(key); }
  TestSigner(const TestSigner &) = delete;
  TestSigner &operator=(const TestSigner &) = delete;

  // The raw 64-byte signature of @message.
  std::string sign(const std::string &message) const {
    std::string sig(64, '\0');
    std::size_t length = sig.size();
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    const bool ok =
        ctx && EVP_DigestSignInit(ctx, nullptr, nullptr, nullptr, key) == 1 &&
        EVP_DigestSign(ctx, reinterpret_cast<unsigned char *>(sig.data()),
                       &length,
                       reinterpret_cast<const unsigned char *>(message.data()),
                       message.size()) == 1;
    EVP_MD_CTX_free(ctx);
    return ok && length == 64 ? sig : std::string{};
  }

  static std::string base64(const std::string &bytes) {
    std::string out(4 * ((bytes.size() + 2) / 3) + 1, '\0');
    const int n = EVP_EncodeBlock(
        reinterpret_cast<unsigned char *>(out.data()),
        reinterpret_cast<const unsigned char *>(bytes.data()),
        static_cast<int>(bytes.size()));
    out.resize(n > 0 ? static_cast<std::size_t>(n) : 0);
    return out;
  }

  static std::string sha256_hex(const std::string &data) {
    unsigned char digest[32];
    unsigned int length = 0;
    EVP_Digest(data.data(), data.size(), digest, &length, EVP_sha256(), nullptr);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    for (unsigned int i = 0; i < length; ++i) {
      out.push_back(kHex[digest[i] >> 4]);
      out.push_back(kHex[digest[i] & 0x0f]);
    }
    return out;
  }
};
