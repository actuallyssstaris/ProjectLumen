#include "test_harness.h"
#include "test_ed25519.hpp"

#include "update/update_signature.hpp"

#include <onion/update_manifest.hpp>
#include <onion/update_store.hpp>

#include <cstdio>
#include <string>

namespace {

constexpr const char *kHash =
    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
// Well-formed only; the signature tests below sign for real.
const std::string kSig = std::string(86, 'A') + "==";

std::string manifest_json(const std::string &version = "0.05a",
                          const std::string &tag = "v0.05a",
                          const std::string &channel = "stable",
                          const std::string &url =
                              "https://git.etawen.dev/Alex0/AniketosHEN/"
                              "releases/download/v0.05a/AniketosHEN.elf",
                          const std::string &hash = kHash,
                          int size = 1024,
                          const std::string &summary = "A new build",
                          const std::string &sig = kSig) {
  return std::string("{\"version\":\"") + version + "\",\"tag\":\"" + tag +
         "\",\"channel\":\"" + channel +
         "\",\"published_at\":\"2026-11-07T12:00:00Z\",\"url\":\"" + url +
         "\",\"sha256\":\"" + hash + "\",\"size\":" + std::to_string(size) +
         ",\"summary\":\"" + summary + "\"" +
         (sig.empty() ? std::string{} : ",\"sig\":\"" + sig + "\"") + "}";
}

int test_accepts_valid_manifest(void) {
  const auto parsed =
      onion::update::parse_manifest(manifest_json());
  TEST_ASSERT_TRUE(parsed.ok);
  TEST_ASSERT_STREQ("0.05a", parsed.manifest.version.c_str());
  TEST_ASSERT_STREQ("v0.05a", parsed.manifest.tag.c_str());
  TEST_ASSERT_STREQ("stable", parsed.manifest.channel.c_str());
  TEST_ASSERT_STREQ(kHash, parsed.manifest.sha256.c_str());
  TEST_ASSERT_EQ_U64(1024, parsed.manifest.size);
  return 0;
}

// Releases are signed: a manifest without sig (0.04t) is not offered.
int test_manifest_signature(void) {
  const std::string url =
      "https://git.etawen.dev/Alex0/AniketosHEN/releases/download/v0.05a/"
      "AniketosHEN.elf";
  auto parsed = onion::update::parse_manifest(manifest_json(
      "0.05a", "v0.05a", "stable", url, kHash, 1024, "A new build", ""));
  TEST_ASSERT_TRUE(!parsed.ok);
  TEST_ASSERT_STREQ("unsigned", parsed.error.c_str());
  // Missing or empty sig is "unsigned"; a sig that is there but bad is not.
  const std::string no_sig = manifest_json(
      "0.05a", "v0.05a", "stable", url, kHash, 1024, "A new build", "");
  const auto error_with_sig = [&](const char *value) {
    std::string json = no_sig;
    json.insert(json.size() - 1, std::string(",\"sig\":") + value);
    return onion::update::parse_manifest(json).error;
  };
  TEST_ASSERT_STREQ("unsigned", error_with_sig("\"\"").c_str());
  TEST_ASSERT_STREQ("unsigned", error_with_sig("null").c_str());
  TEST_ASSERT_STREQ("signature", error_with_sig("7").c_str());
  parsed = onion::update::parse_manifest(manifest_json(
      "0.05a", "v0.05a", "stable", url, kHash, 1024, "A new build", "AAAA"));
  TEST_ASSERT_STREQ("signature", parsed.error.c_str());

  TestSigner signer;
  TEST_ASSERT_TRUE(signer.key != nullptr);
  const std::string message =
      onion::update::signed_message("0.05a", 1024, kHash);
  const std::string expected = "AniketosHEN|0.05a|1024|" + std::string(kHash);
  TEST_ASSERT_STREQ(expected.c_str(), message.c_str());
  const std::string sig = TestSigner::base64(signer.sign(message));
  parsed = onion::update::parse_manifest(manifest_json(
      "0.05a", "v0.05a", "stable", url, kHash, 1024, "A new build", sig));
  TEST_ASSERT_TRUE(parsed.ok);
  TEST_ASSERT_STREQ(sig.c_str(), parsed.manifest.sig.c_str());
  TEST_ASSERT_TRUE(onion::update::signature_valid(signer.pub, parsed.manifest));

  // Every signed field counts.
  onion::update::Manifest changed = parsed.manifest;
  changed.version = "0.05b";
  TEST_ASSERT_TRUE(!onion::update::signature_valid(signer.pub, changed));
  changed = parsed.manifest;
  changed.size = 1025;
  TEST_ASSERT_TRUE(!onion::update::signature_valid(signer.pub, changed));
  changed = parsed.manifest;
  changed.sha256[0] = 'f';
  TEST_ASSERT_TRUE(!onion::update::signature_valid(signer.pub, changed));
  // Another key, and the all-zero placeholder, reject it.
  TestSigner other;
  TEST_ASSERT_TRUE(!onion::update::signature_valid(other.pub, parsed.manifest));
  const std::uint8_t zero[32] = {};
  TEST_ASSERT_TRUE(!onion::update::signature_valid(zero, parsed.manifest));
  // This test build trusts the placeholder only, so nothing verifies.
  TEST_ASSERT_TRUE(!onion::update::release_signature_valid(parsed.manifest));
  return 0;
}

int test_rejects_bad_manifest(void) {
  TEST_ASSERT_TRUE(!onion::update::parse_manifest("").ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest("[]").ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest(
                        manifest_json("0.05a", "v0.05b"))
                        .ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest(
                        manifest_json("0.05a", "v0.05a", "nightly"))
                        .ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest(
                        manifest_json("0.05a", "v0.05a", "stable",
                                      "http://git.etawen.dev/x/AniketosHEN.elf"))
                        .ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest(
                        manifest_json("0.05a", "v0.05a", "stable",
                                      "https://evil.example/AniketosHEN.elf"))
                        .ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest(
                        manifest_json("0.05a", "v0.05a", "stable",
                                      "https://git.etawen.dev/x/AniketosHEN.bin"))
                        .ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest(
                        manifest_json("0.05a", "v0.05a", "stable",
                                      "https://git.etawen.dev/x/AniketosHEN.elf",
                                      "abc"))
                        .ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest(
                        manifest_json("0.05a", "v0.05a", "stable",
                                      "https://git.etawen.dev/x/AniketosHEN.elf",
                                      kHash, 0))
                        .ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest(
                        manifest_json("0.05a", "v0.05a", "stable",
                                      "https://git.etawen.dev/x/AniketosHEN.elf",
                                      kHash, 1,
                                      std::string(301, 'a')))
                        .ok);
  TEST_ASSERT_TRUE(!onion::update::parse_manifest(
                        std::string(onion::update::kMaxManifestBytes + 1, ' '))
                        .ok);
  // The old GitHub hosts and look-alikes of the Forgejo host are refused.
  const char *const refused[] = {
      "https://github.com/xS3Cx/AniketosHEN/releases/download/v0.05a/A.elf",
      "https://objects.githubusercontent.com/x/AniketosHEN.elf",
      "https://git.etawen.dev.evil.example/x/AniketosHEN.elf",
      "https://evil.git.etawen.dev/x/AniketosHEN.elf",
      "https://git.etawen.dev@evil.example/x/AniketosHEN.elf",
  };
  for (const char *url : refused)
    TEST_ASSERT_TRUE(!onion::update::valid_manifest_url(url));
  TEST_ASSERT_TRUE(onion::update::valid_manifest_url(
      "https://GIT.etawen.dev:443/Alex0/AniketosHEN/releases/download/v1/A.elf"));
  return 0;
}

std::string read_fixture(const char *name) {
  FILE *file = std::fopen(
      (std::string(ONION_TEST_DIR "/fixtures/update/") + name).c_str(), "rb");
  if (!file)
    return {};
  std::string body;
  char buffer[4096];
  std::size_t n = 0;
  while ((n = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
    body.append(buffer, n);
  std::fclose(file);
  return body;
}

std::string replace_all(std::string text, const std::string &from,
                        const std::string &to) {
  for (std::size_t at = text.find(from); at != std::string::npos;
       at = text.find(from, at + to.size()))
    text.replace(at, from.size(), to);
  return text;
}

// forgejo_releases_latest.json is a verbatim GET /api/v1/repos/earthonion/
// garlic-savemgr/releases/latest from git.etawen.dev (one .elf asset).
int test_latest_release(void) {
  const std::string real = read_fixture("forgejo_releases_latest.json");
  TEST_ASSERT_TRUE(!real.empty());
  auto found = onion::update::parse_latest_release(real);
  TEST_ASSERT_TRUE(!found.ok);
  TEST_ASSERT_STREQ("not_found", found.error.c_str());
  // The real asset URL passes the same host check the ELF download uses.
  TEST_ASSERT_TRUE(onion::update::valid_manifest_url(
      "https://git.etawen.dev/earthonion/garlic-savemgr/releases/download/"
      "v1.15-beta14/garlic-savemgr.elf"));

  // The same release with its asset named update.json (size stays real
  // only where it fits a manifest).
  std::string with_manifest =
      replace_all(real, "garlic-savemgr.elf", "update.json");
  with_manifest = replace_all(with_manifest, "\"size\":1746968", "\"size\":412");
  found = onion::update::parse_latest_release(with_manifest);
  TEST_ASSERT_TRUE(found.ok);
  TEST_ASSERT_STREQ("https://git.etawen.dev/earthonion/garlic-savemgr/releases/"
                    "download/v1.15-beta14/update.json",
                    found.manifest_url.c_str());

  // An update.json larger than a manifest may be is refused up front.
  found = onion::update::parse_latest_release(
      replace_all(real, "garlic-savemgr.elf", "update.json"));
  TEST_ASSERT_TRUE(!found.ok);
  TEST_ASSERT_STREQ("size", found.error.c_str());

  // An update.json asset served from another host is refused.
  found = onion::update::parse_latest_release(replace_all(
      with_manifest, "https://git.etawen.dev/earthonion",
      "https://evil.example/earthonion"));
  TEST_ASSERT_TRUE(!found.ok);
  TEST_ASSERT_STREQ("url", found.error.c_str());

  TEST_ASSERT_TRUE(!onion::update::parse_latest_release("").ok);
  TEST_ASSERT_TRUE(!onion::update::parse_latest_release("{}").ok);
  TEST_ASSERT_TRUE(!onion::update::parse_latest_release("not json").ok);
  TEST_ASSERT_TRUE(
      !onion::update::parse_latest_release(
           std::string(onion::update::kMaxReleaseBytes + 1, ' '))
           .ok);
  return 0;
}

int test_version_helpers(void) {
  TEST_ASSERT_STREQ("0.05a",
                    onion::update::normalize_version(" v0.05a ").c_str());
  TEST_ASSERT_TRUE(onion::update::valid_version("0.05a"));
  TEST_ASSERT_TRUE(!onion::update::valid_version("bad version"));
  TEST_ASSERT_TRUE(onion::update::development_version("dirty-unknown"));
  TEST_ASSERT_TRUE(onion::update::development_version("0.04n-dirty"));
  TEST_ASSERT_TRUE(!onion::update::development_version("0.04n"));
  onion::update::Manifest manifest;
  manifest.version = "0.05a";
  TEST_ASSERT_TRUE(onion::update::manifest_newer("0.04n", manifest));
  TEST_ASSERT_TRUE(!onion::update::manifest_newer("0.05a", manifest));
  TEST_ASSERT_TRUE(!onion::update::manifest_newer("0.06a", manifest));
  TEST_ASSERT_TRUE(!onion::update::manifest_newer("0.04n-dirty", manifest));
  return 0;
}

int test_channel_and_paths(void) {
  TEST_ASSERT_TRUE(onion::update::valid_channel("stable"));
  TEST_ASSERT_TRUE(!onion::update::valid_channel("beta"));
  TEST_ASSERT_TRUE(!onion::update::valid_channel("nightly"));
  TEST_ASSERT_TRUE(onion::update::latest_release_url("stable") ==
                   "https://git.etawen.dev/api/v1/repos/Alex0/AniketosHEN/"
                   "releases/latest");
  TEST_ASSERT_TRUE(onion::update::update_host_url(
      onion::update::latest_release_url("stable")));
  const std::string invalid = onion::update::manifest_cache_path("../../x");
  TEST_ASSERT_TRUE(invalid.ends_with("/latest-stable.json"));
  return 0;
}

} // namespace

extern "C" int test_update_manifest_suite(void) {
  int failures = 0;
  failures += onion_test_run("update.manifest_valid", test_accepts_valid_manifest);
  failures += onion_test_run("update.manifest_rejects", test_rejects_bad_manifest);
  failures += onion_test_run("update.manifest_signature", test_manifest_signature);
  failures += onion_test_run("update.version_helpers", test_version_helpers);
  failures += onion_test_run("update.channel_paths", test_channel_and_paths);
  failures += onion_test_run("update.latest_release", test_latest_release);
  return failures;
}
