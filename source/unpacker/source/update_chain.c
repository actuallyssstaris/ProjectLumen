/* Copyright (C) 2026 OnionHEN / LightningMods
 *
 * Chain-load decisions. See update_chain.h and docs/update.md.
 */

#include "update_chain.h"

#include "mc4/base64.h"
#include "sha256.h"
#include "tweetnacl.h"

#include <onion/version_compare.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* TweetNaCl's key generation calls this; only crypto_sign_open is used. */
void randombytes(unsigned char *out, unsigned long long size);
void randombytes(unsigned char *out, unsigned long long size) {
  (void)out;
  (void)size;
  abort();
}

/* The value after "key": in @json, or NULL. The files are small and written
 * by util and this unpacker; this only has to be safe on anything. A quote
 * inside a JSON string is escaped, so "key" cannot match inside a value. */
static const char *field(const char *json, const char *key) {
  char pattern[24];
  const int n = snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  if (!json || n <= 0 || (size_t)n >= sizeof(pattern))
    return NULL;
  const char *p = strstr(json, pattern);
  if (!p)
    return NULL;
  p += n;
  p += strspn(p, " \t\r\n");
  if (*p++ != ':')
    return NULL;
  return p + strspn(p, " \t\r\n");
}

/* A non-negative integer below 2^53, else -1. */
static long long number_field(const char *json, const char *key) {
  const char *p = field(json, key);
  if (!p || *p < '0' || *p > '9')
    return -1;
  long long value = 0;
  for (; *p >= '0' && *p <= '9'; ++p)
    if ((value = value * 10 + (*p - '0')) > (1LL << 53))
      return -1;
  return *p == '.' || *p == 'e' || *p == 'E' ? -1 : value;
}

/* A quoted string of 1 to @size - 1 characters from @charset. */
static bool string_field(const char *json, const char *key,
                         const char *charset, char *out, size_t size) {
  const char *p = field(json, key);
  if (!p || *p++ != '"')
    return false;
  const size_t length = strspn(p, charset);
  if (length == 0 || length >= size || p[length] != '"')
    return false;
  memcpy(out, p, length);
  out[length] = '\0';
  return true;
}

static const char kVersionChars[] =
    "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._+-";
static const char kBase64Chars[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";

static bool has_format(const char *json) { return number_field(json, "format") >= 1; }

bool update_chain_parse_ready(const char *json, UpdateReady *out) {
  char sig[89];
  memset(out, 0, sizeof(*out));
  const long long size = number_field(json, "size");
  if (!has_format(json) || size < 1 ||
      (unsigned long long)size > ONION_UPDATE_MAX_BYTES ||
      !string_field(json, "version", kVersionChars, out->version,
                    sizeof(out->version)) ||
      !string_field(json, "sha256", "0123456789abcdef", out->sha256,
                    sizeof(out->sha256)) ||
      strlen(out->sha256) != UPDATE_CHAIN_SHA256_HEX ||
      !string_field(json, "sig", kBase64Chars, sig, sizeof(sig)) ||
      strlen(sig) != 88)
    return false;
  size_t decoded_size = 0;
  unsigned char *decoded =
      base64_decode((const unsigned char *)sig, 88, &decoded_size);
  const bool ok = decoded && decoded_size == sizeof(out->sig);
  if (ok)
    memcpy(out->sig, decoded, sizeof(out->sig));
  free(decoded);
  out->size = (unsigned long long)size;
  return ok;
}

bool update_chain_parse_attempt(const char *json, UpdateAttempt *out) {
  memset(out, 0, sizeof(*out));
  const long long count = number_field(json, "count");
  const long long failed = number_field(json, "failed");
  const long long sent = number_field(json, "sent");
  if (!has_format(json) || count < 0 || count > 1000 || failed < 0 ||
      failed > 1000 ||
      !string_field(json, "version", kVersionChars, out->version,
                    sizeof(out->version)))
    return false;
  out->count = (int)count;
  out->failed = (int)failed;
  out->sent = sent == 1;
  return true;
}

bool update_chain_format_attempt(const UpdateAttempt *attempt, char *out,
                                 size_t size) {
  const int n = snprintf(
      out, size, "{\"format\":%d,\"version\":\"%s\",\"count\":%d,"
                 "\"failed\":%d,\"sent\":%d}\n",
      ONION_UPDATE_FORMAT, attempt->version, attempt->count, attempt->failed,
      attempt->sent ? 1 : 0);
  return n > 0 && (size_t)n < size;
}

/* Matches util's development_version(): such builds never update. */
static bool development(const char *version) {
  return !version || !version[0] || strstr(version, "dirty") ||
         strstr(version, "unknown");
}

bool update_chain_wanted(const char *own_version, const UpdateReady *ready) {
  return ready && ready->version[0] && !development(own_version) &&
         strpbrk(ready->version, "0123456789") &&
         onion_version_compare(ready->version, own_version) > 0;
}

/* The PS5 SDK's libc has no memmem. */
static bool contains(const uint8_t *data, size_t size, const char *text) {
  const size_t length = strlen(text);
  for (size_t i = 0; length && i + length <= size; ++i)
    if (data[i] == (uint8_t)text[0] && memcmp(data + i, text, length) == 0)
      return true;
  return false;
}

static bool signature_ok(const UpdateReady *ready, const uint8_t *pubkey) {
  /* crypto_sign_open takes the signature followed by the message. */
  uint8_t signed_message[64 + 160], scratch[sizeof(signed_message)];
  const int n = snprintf((char *)signed_message + 64, sizeof(signed_message) - 64,
                         ONION_UPDATE_SIGNED_FORMAT, ready->version,
                         ready->size, ready->sha256);
  if (n <= 0 || (size_t)n >= sizeof(signed_message) - 64)
    return false;
  memcpy(signed_message, ready->sig, 64);
  unsigned long long length = 0;
  return crypto_sign_open(scratch, &length, signed_message,
                          64 + (unsigned long long)n, pubkey) == 0;
}

static bool sha256_ok(const uint8_t *data, size_t size, const char *hex) {
  static const char kHex[] = "0123456789abcdef";
  SHA256_CTX ctx;
  uint8_t digest[SHA256_BLOCK_SIZE];
  sha256_init(&ctx);
  sha256_update(&ctx, data, size);
  sha256_final(&ctx, digest);
  for (int i = 0; i < SHA256_BLOCK_SIZE; ++i)
    if (hex[2 * i] != kHex[digest[i] >> 4] ||
        hex[2 * i + 1] != kHex[digest[i] & 0x0f])
      return false;
  return true;
}

/* Why the staged build cannot be started, or NULL when it can. */
static const char *verify(const UpdateChainInput *in) {
  const UpdateReady *ready = in->ready;
  char tag[sizeof(ONION_HEN_VERSION_TAG_PREFIX) + UPDATE_CHAIN_VERSION_MAX + 1];
  snprintf(tag, sizeof(tag), "%s%s;", ONION_HEN_VERSION_TAG_PREFIX,
           ready->version);
  if (!in->pubkey)
    return "no update key in this build";
  if (!in->elf)
    return "staged ELF missing or unreadable";
  if (in->elf_size != ready->size)
    return "size differs";
  if (!sha256_ok(in->elf, in->elf_size, ready->sha256))
    return "SHA-256 differs";
  if (!signature_ok(ready, in->pubkey))
    return "signature invalid";
  if (in->elf_size < 4 || memcmp(in->elf, "\x7f" "ELF", 4) != 0)
    return "not an ELF";
  if (!contains(in->elf, in->elf_size, tag))
    return "version tag missing";
  return NULL;
}

UpdateChainAction update_chain_decide(const UpdateChainInput *in,
                                      UpdateAttempt *next, const char **why) {
  const char *reason = NULL;
  UpdateAttempt attempt;
  UpdateChainAction action = UPDATE_CHAIN_NONE;
  memset(&attempt, 0, sizeof(attempt));

  if (!in || !in->ready) {
    reason = "no staged update";
  } else if (!update_chain_wanted(in->own_version, in->ready)) {
    reason = "staged update is not newer";
  } else if (in->skip) {
    reason = "skip_update is set";
  } else if ((reason = verify(in)) != NULL) {
    action = UPDATE_CHAIN_INVALID;
  } else {
    const UpdateAttempt *last =
        in->attempt && strcmp(in->attempt->version, in->ready->version) == 0
            ? in->attempt
            : NULL;
    snprintf(attempt.version, sizeof(attempt.version), "%s",
             in->ready->version);
    attempt.count = last ? last->count : 0;
    attempt.failed = last ? last->failed : 0;
    /* The start before this one was the staged build, and it ended in a
       restart (or never got anywhere, several times over). */
    if (last && last->sent &&
        (in->previous_cut_short || last->count >= UPDATE_CHAIN_MAX_SILENT)) {
      ++attempt.failed;
      attempt.count = 0;
      attempt.sent = false;
      action = attempt.failed >= UPDATE_CHAIN_MAX_FAILED ? UPDATE_CHAIN_REJECT
                                                         : UPDATE_CHAIN_PAUSE;
      reason = action == UPDATE_CHAIN_REJECT ? "did not start twice in a row"
                                             : "did not start last time";
    } else {
      ++attempt.count;
      attempt.sent = true;
      action = UPDATE_CHAIN_SEND;
      reason = "verified";
    }
  }
  if (why)
    *why = reason;
  if (next)
    *next = attempt;
  return action;
}
