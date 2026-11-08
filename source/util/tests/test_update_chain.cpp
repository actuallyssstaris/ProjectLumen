/* Host tests for the unpacker's chain-load decisions (update_chain.c): the
 * same code that decides on the console, signatures made with a throwaway
 * key. */
#include "test_harness.h"
#include "test_ed25519.hpp"

#include "update_chain.h"

#include <onion/update_key.h>
#include <onion/version_compare.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace {

constexpr const char *kOwn = "0.04t";

// A stand-in AniketosHEN.elf built as @version, signed for @ready_version.
struct Staged {
  std::string elf;
  UpdateReady ready{};
};

std::string elf_for(const std::string &version) {
  std::string elf("\x7f" "ELF\x02\x01\x01", 7);
  elf.append(300, '\0');
  elf += "AniketosHEN version=" + version + ";";
  elf.append(100, 'x');
  return elf;
}

Staged staged(const TestSigner &signer, const std::string &version = "0.05a",
              const std::string &built_as = "") {
  Staged s;
  s.elf = elf_for(built_as.empty() ? version : built_as);
  std::snprintf(s.ready.version, sizeof(s.ready.version), "%s",
                version.c_str());
  s.ready.size = s.elf.size();
  const std::string sha = TestSigner::sha256_hex(s.elf);
  std::snprintf(s.ready.sha256, sizeof(s.ready.sha256), "%s", sha.c_str());
  const std::string sig = signer.sign("AniketosHEN|" + version + "|" +
                                      std::to_string(s.elf.size()) + "|" + sha);
  std::memcpy(s.ready.sig, sig.data(), 64);
  return s;
}

UpdateChainInput input(const Staged &s, const TestSigner &signer) {
  UpdateChainInput in{};
  in.own_version = kOwn;
  in.ready = &s.ready;
  in.elf = reinterpret_cast<const std::uint8_t *>(s.elf.data());
  in.elf_size = s.elf.size();
  in.pubkey = signer.pub;
  return in;
}

UpdateAttempt attempt(const char *version, int count, int failed, bool sent) {
  UpdateAttempt a{};
  std::snprintf(a.version, sizeof(a.version), "%s", version);
  a.count = count;
  a.failed = failed;
  a.sent = sent;
  return a;
}

int test_chain_versions(void) {
  TestSigner signer;
  TEST_ASSERT_TRUE(signer.key != nullptr);
  UpdateChainInput in{};
  in.own_version = kOwn;
  const char *why = nullptr;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_NONE, update_chain_decide(&in, nullptr, &why));
  TEST_ASSERT_STREQ("no staged update", why);

  Staged s = staged(signer);
  in = input(s, signer);
  UpdateAttempt next{};
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_SEND, update_chain_decide(&in, &next, &why));
  TEST_ASSERT_STREQ("0.05a", next.version);
  TEST_ASSERT_EQ_INT(1, next.count);
  TEST_ASSERT_EQ_INT(0, next.failed);
  TEST_ASSERT_TRUE(next.sent);

  // The chained build itself, and an older one: our own build starts.
  in.own_version = "0.05a";
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_NONE, update_chain_decide(&in, nullptr, &why));
  in.own_version = "v0.05a";
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_NONE, update_chain_decide(&in, nullptr, &why));
  in.own_version = "0.06";
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_NONE, update_chain_decide(&in, nullptr, &why));
  TEST_ASSERT_STREQ("staged update is not newer", why);
  // Development builds never update.
  in.own_version = "dirty-1234abc";
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_NONE, update_chain_decide(&in, nullptr, &why));
  in.own_version = "v0.04t";
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_SEND, update_chain_decide(&in, nullptr, &why));

  TEST_ASSERT_TRUE(onion_version_compare("0.05a", "0.04t") > 0);
  TEST_ASSERT_TRUE(onion_version_compare("0.04t", "0.04t") == 0);
  TEST_ASSERT_TRUE(onion_version_compare("0.04s", "0.04t") < 0);

  // skip_update is the manual off switch.
  in = input(s, signer);
  in.skip = true;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_NONE, update_chain_decide(&in, nullptr, &why));
  TEST_ASSERT_STREQ("skip_update is set", why);
  return 0;
}

int test_chain_verification(void) {
  TestSigner signer;
  TestSigner other;
  const char *why = nullptr;
  Staged s = staged(signer);
  UpdateChainInput in = input(s, signer);

  Staged bad_hash = s;
  bad_hash.ready.sha256[0] = bad_hash.ready.sha256[0] == '0' ? '1' : '0';
  in = input(bad_hash, signer);
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_INVALID, update_chain_decide(&in, nullptr, &why));
  TEST_ASSERT_STREQ("SHA-256 differs", why);

  Staged bad_sig = s;
  bad_sig.ready.sig[10] ^= 0x01;
  in = input(bad_sig, signer);
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_INVALID, update_chain_decide(&in, nullptr, &why));
  TEST_ASSERT_STREQ("signature invalid", why);

  // Signed by a key this build does not trust.
  in = input(s, other);
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_INVALID, update_chain_decide(&in, nullptr, &why));
  TEST_ASSERT_STREQ("signature invalid", why);

  // No usable key (the placeholder): nothing starts.
  std::uint8_t zero_key[32];
  TEST_ASSERT_TRUE(!onion_update_parse_pubkey(
      "0000000000000000000000000000000000000000000000000000000000000000",
      zero_key));
  TEST_ASSERT_TRUE(!onion_update_parse_pubkey("abc", zero_key));
  std::uint8_t parsed[32];
  char hex[65];
  for (int i = 0; i < 32; ++i)
    std::snprintf(hex + 2 * i, 3, "%02x", signer.pub[i]);
  TEST_ASSERT_TRUE(onion_update_parse_pubkey(hex, parsed));
  TEST_ASSERT_MEMEQ(signer.pub, parsed, 32);
  in = input(s, signer);
  in.pubkey = nullptr;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_INVALID, update_chain_decide(&in, nullptr, &why));

  // A correctly signed ELF whose tag names another version.
  Staged mislabelled = staged(signer, "0.05a", "0.05b");
  in = input(mislabelled, signer);
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_INVALID, update_chain_decide(&in, nullptr, &why));
  TEST_ASSERT_STREQ("version tag missing", why);

  // The size in ready.json is signed and must match the file.
  in = input(s, signer);
  in.elf_size -= 1;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_INVALID, update_chain_decide(&in, nullptr, &why));
  TEST_ASSERT_STREQ("size differs", why);
  in = input(s, signer);
  in.elf = nullptr;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_INVALID, update_chain_decide(&in, nullptr, &why));

  // Not an ELF, though signed.
  Staged text = staged(signer);
  text.elf[0] = 'X';
  Staged resigned = text;
  {
    const std::string sha = TestSigner::sha256_hex(text.elf);
    std::snprintf(resigned.ready.sha256, sizeof(resigned.ready.sha256), "%s",
                  sha.c_str());
    const std::string sig = signer.sign("AniketosHEN|0.05a|" +
                                        std::to_string(text.elf.size()) + "|" +
                                        sha);
    std::memcpy(resigned.ready.sig, sig.data(), 64);
  }
  in = input(resigned, signer);
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_INVALID, update_chain_decide(&in, nullptr, &why));
  TEST_ASSERT_STREQ("not an ELF", why);
  return 0;
}

int test_chain_rollback(void) {
  TestSigner signer;
  const char *why = nullptr;
  Staged s = staged(signer);
  UpdateChainInput in = input(s, signer);
  UpdateAttempt next{};

  // Another version's attempt does not count.
  UpdateAttempt last = attempt("0.04z", 5, 1, true);
  in.attempt = &last;
  in.previous_cut_short = true;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_SEND, update_chain_decide(&in, &next, &why));
  TEST_ASSERT_EQ_INT(1, next.count);
  TEST_ASSERT_EQ_INT(0, next.failed);

  // A handover that started and ran up to now: try again.
  last = attempt("0.05a", 1, 0, true);
  in.previous_cut_short = false;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_SEND, update_chain_decide(&in, &next, &why));
  TEST_ASSERT_EQ_INT(2, next.count);

  // Cut short once: our own build this time, the update stays.
  in.previous_cut_short = true;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_PAUSE, update_chain_decide(&in, &next, &why));
  TEST_ASSERT_STREQ("did not start last time", why);
  TEST_ASSERT_EQ_INT(1, next.failed);
  TEST_ASSERT_EQ_INT(0, next.count);
  TEST_ASSERT_TRUE(!next.sent);

  // The start after the pause was our own: if it is cut short, that is not
  // held against the update. It is tried again.
  last = next;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_SEND, update_chain_decide(&in, &next, &why));
  TEST_ASSERT_EQ_INT(1, next.count);
  TEST_ASSERT_EQ_INT(1, next.failed);
  TEST_ASSERT_TRUE(next.sent);

  // Cut short a second time in a row: set aside.
  last = next;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_REJECT, update_chain_decide(&in, &next, &why));
  TEST_ASSERT_STREQ("did not start twice in a row", why);

  // Three handovers that never reached "running" count as one failure.
  last = attempt("0.05a", UPDATE_CHAIN_MAX_SILENT, 0, true);
  in.previous_cut_short = false;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_PAUSE, update_chain_decide(&in, &next, &why));
  last = attempt("0.05a", UPDATE_CHAIN_MAX_SILENT, 1, true);
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_REJECT, update_chain_decide(&in, &next, &why));

  // skip_update wins over everything; a broken file is set aside first.
  in.skip = true;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_NONE, update_chain_decide(&in, &next, &why));
  in.skip = false;
  Staged broken = s;
  broken.ready.sig[0] ^= 0x80;
  in.ready = &broken.ready;
  TEST_ASSERT_EQ_INT(UPDATE_CHAIN_INVALID, update_chain_decide(&in, &next, &why));
  return 0;
}

int test_chain_files(void) {
  TestSigner signer;
  const std::string sig = TestSigner::base64(signer.sign("x"));
  const std::string sha(64, 'a');
  const std::string ready =
      "{\n\t\"summary\":\t\"says \\\"version\\\": \\\"9.9\\\"\",\n"
      "\t\"format\":\t1,\n\t\"version\":\t\"0.05a\",\n\t\"sha256\":\t\"" +
      sha + "\",\n\t\"size\":\t1048576,\n\t\"sig\":\t\"" + sig + "\",\n"
      "\t\"future\":\t{\"x\": [1, 2]},\n\t\"downloaded_at\":\t1793544000\n}";
  UpdateReady parsed{};
  TEST_ASSERT_TRUE(update_chain_parse_ready(ready.c_str(), &parsed));
  TEST_ASSERT_STREQ("0.05a", parsed.version);
  TEST_ASSERT_EQ_U64(1048576, parsed.size);
  TEST_ASSERT_STREQ(sha.c_str(), parsed.sha256);
  TEST_ASSERT_MEMEQ(signer.sign("x").data(), parsed.sig, 64);

  // 0.04t's ready.json: no format, no sig. Ignored.
  const std::string old_ready = "{\"version\":\"0.05a\",\"sha256\":\"" + sha +
                                "\",\"size\":10,\"summary\":\"s\"}";
  TEST_ASSERT_TRUE(!update_chain_parse_ready(old_ready.c_str(), &parsed));
  const std::string no_format = "{\"version\":\"0.05a\",\"sha256\":\"" + sha +
                                "\",\"size\":10,\"sig\":\"" + sig + "\"}";
  TEST_ASSERT_TRUE(!update_chain_parse_ready(no_format.c_str(), &parsed));
  // A later format is read the same way.
  const std::string format2 = "{\"format\":2,\"version\":\"0.05a\",\"sha256\":\"" +
                              sha + "\",\"size\":10,\"sig\":\"" + sig + "\"}";
  TEST_ASSERT_TRUE(update_chain_parse_ready(format2.c_str(), &parsed));
  const std::string short_sig = "{\"format\":1,\"version\":\"0.05a\",\"sha256\":\"" +
                                sha + "\",\"size\":10,\"sig\":\"AAAA\"}";
  TEST_ASSERT_TRUE(!update_chain_parse_ready(short_sig.c_str(), &parsed));
  const std::string bad_version =
      "{\"format\":1,\"version\":\"0.05a;x\",\"sha256\":\"" + sha +
      "\",\"size\":10,\"sig\":\"" + sig + "\"}";
  TEST_ASSERT_TRUE(!update_chain_parse_ready(bad_version.c_str(), &parsed));
  TEST_ASSERT_TRUE(!update_chain_parse_ready("", &parsed));
  TEST_ASSERT_TRUE(!update_chain_parse_ready("{", &parsed));

  UpdateAttempt a = attempt("0.05a", 2, 1, true);
  char text[160];
  TEST_ASSERT_TRUE(update_chain_format_attempt(&a, text, sizeof(text)));
  TEST_ASSERT_STREQ(
      "{\"format\":1,\"version\":\"0.05a\",\"count\":2,\"failed\":1,\"sent\":1}\n",
      text);
  UpdateAttempt back{};
  TEST_ASSERT_TRUE(update_chain_parse_attempt(text, &back));
  TEST_ASSERT_STREQ("0.05a", back.version);
  TEST_ASSERT_EQ_INT(2, back.count);
  TEST_ASSERT_EQ_INT(1, back.failed);
  TEST_ASSERT_TRUE(back.sent);
  TEST_ASSERT_TRUE(!update_chain_format_attempt(&a, text, 10));
  TEST_ASSERT_TRUE(!update_chain_parse_attempt("{\"version\":\"0.05a\"}", &back));
  return 0;
}

} // namespace

extern "C" int test_update_chain_suite(void) {
  int failures = 0;
  failures += onion_test_run("update_chain.versions", test_chain_versions);
  failures += onion_test_run("update_chain.verification", test_chain_verification);
  failures += onion_test_run("update_chain.rollback", test_chain_rollback);
  failures += onion_test_run("update_chain.files", test_chain_files);
  return failures;
}
