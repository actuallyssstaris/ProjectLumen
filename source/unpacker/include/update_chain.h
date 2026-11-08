/* Copyright (C) 2026 OnionHEN / LightningMods
 *
 * Chain-load on start (docs/update.md): when util has staged a newer, signed
 * AniketosHEN.elf, the unpacker hands that build to the elfldr instead of its
 * own bootstrapper. This half is pure (no files, no sockets) so the host tests
 * run the same decisions; update_chain_run.c does the I/O.
 */
#pragma once

#include <onion/update_files.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { UPDATE_CHAIN_VERSION_MAX = 33, UPDATE_CHAIN_SHA256_HEX = 64 };

/* ready.json, as far as the unpacker needs it. */
typedef struct UpdateReady {
  char version[UPDATE_CHAIN_VERSION_MAX];
  unsigned long long size;
  char sha256[UPDATE_CHAIN_SHA256_HEX + 1];
  uint8_t sig[64];
} UpdateReady;

/* The attempt file: the handovers of @version since it last reached
 * "running" (@count), how many of its starts in a row failed (@failed), and
 * whether the start before this one was @version (@sent). */
typedef struct UpdateAttempt {
  char version[UPDATE_CHAIN_VERSION_MAX];
  int count;
  int failed;
  bool sent;
} UpdateAttempt;

typedef struct UpdateChainInput {
  const char *own_version;      /* ONIONHEN_VERSION of this unpacker */
  const UpdateReady *ready;     /* NULL: none, or not one this reader knows */
  const uint8_t *elf;           /* the staged ELF, NULL when unread */
  size_t elf_size;
  const uint8_t *pubkey;        /* 32 bytes; NULL: no usable key */
  bool skip;                    /* a skip_update file exists */
  const UpdateAttempt *attempt; /* NULL: no attempt file */
  bool previous_cut_short;      /* the last start ended in a restart */
} UpdateChainInput;

typedef enum UpdateChainAction {
  UPDATE_CHAIN_NONE = 0, /* start our own build, nothing to say */
  UPDATE_CHAIN_SEND,     /* hand the staged ELF to the elfldr */
  UPDATE_CHAIN_PAUSE,    /* it failed once: our own build this time */
  UPDATE_CHAIN_REJECT,   /* it failed twice in a row: set it aside */
  UPDATE_CHAIN_INVALID,  /* it does not verify: set it aside */
} UpdateChainAction;

/* Starts in a row that may fail before a staged build is set aside. */
enum { UPDATE_CHAIN_MAX_FAILED = 2 };
/* Handovers without "running" (and without a restart) that count as one
 * failed start. */
enum { UPDATE_CHAIN_MAX_SILENT = 3 };

/* The fields of a ready.json; false when it is no ready.json this reader
 * can use (an older one without "sig" or "format", or a field is missing). */
bool update_chain_parse_ready(const char *json, UpdateReady *out);
/* The attempt file; false when it is not one. */
bool update_chain_parse_attempt(const char *json, UpdateAttempt *out);
/* The attempt file's text; false when @size is too small. */
bool update_chain_format_attempt(const UpdateAttempt *attempt, char *out,
                                 size_t size);

/* True when @ready names a release build newer than @own_version: only then
 * is the staged ELF worth reading. */
bool update_chain_wanted(const char *own_version, const UpdateReady *ready);

/* What to do. @why (may be NULL) gets a short reason for the log. For SEND,
 * PAUSE and REJECT, @next (may be NULL) gets the attempt file to write. */
UpdateChainAction update_chain_decide(const UpdateChainInput *in,
                                      UpdateAttempt *next, const char **why);

#ifdef __cplusplus
}
#endif
