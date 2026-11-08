/* Copyright (C) 2026 OnionHEN / LightningMods
 *
 * Chain-load on start: the files and the 9021 handover around
 * update_chain_decide(). Any failure leaves the start to our own build.
 */

#include "update_chain_run.h"

#include "update_chain.h"

#include <elfldr_remote.h>
#include <onion/boot_safety.h>
#include <onion/fs.h>
#include <onion/log.h>
#include <onion/notify.h>
#include <onion/update_key.h>
#include <onion/version.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Every build carries its version as plain text: a staged build is only
   started when its tag names the version ready.json does. */
__attribute__((used)) static const char kVersionTag[] =
    ONION_HEN_VERSION_TAG_PREFIX ONIONHEN_VERSION ";";

/* The whole regular file at @path, at most @limit bytes, in a malloc'd
   buffer; NULL otherwise. Text files get a terminating NUL. */
static uint8_t *read_file(const char *path, size_t limit, size_t *size) {
  struct stat st;
  const int fd = open(path, O_RDONLY);
  if (fd < 0)
    return NULL;
  uint8_t *data = NULL;
  size_t used = 0;
  if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 0 &&
      (unsigned long long)st.st_size <= limit)
    data = malloc((size_t)st.st_size + 1);
  while (data && used < (size_t)st.st_size) {
    const ssize_t n = read(fd, data + used, (size_t)st.st_size - used);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    used += (size_t)n;
  }
  close(fd);
  if (!data || used != (size_t)st.st_size) {
    free(data);
    return NULL;
  }
  data[used] = '\0';
  *size = used;
  return data;
}

static bool skip_requested(void) {
  char path[64];
  if (if_exists(ONION_DIST_DATA_ROOT "/" ONION_UPDATE_SKIP_NAME))
    return true;
  for (int usb = 0; usb < 8; ++usb) {
    snprintf(path, sizeof(path), "/mnt/usb%d/" ONION_DIST_DIR_NAME "/%s", usb,
             ONION_UPDATE_SKIP_NAME);
    if (if_exists(path))
      return true;
  }
  return false;
}

static bool write_attempt(const UpdateAttempt *attempt) {
  char text[160];
  return update_chain_format_attempt(attempt, text, sizeof(text)) &&
         write_file_atomic(ONION_UPDATE_ATTEMPT_PATH, text, strlen(text));
}

/* ready.json becomes rejected.json: util offers the version again. */
static void set_aside(void) {
  if (rename(ONION_UPDATE_READY_PATH, ONION_UPDATE_REJECTED_PATH) != 0)
    LOG_WARN("update: cannot set the staged update aside (%s)",
             strerror(errno));
  unlink(ONION_UPDATE_ATTEMPT_PATH);
}

bool update_chain_run(void) {
  LOG_INFO("%s", kVersionTag);
  size_t size = 0;
  char *text = (char *)read_file(ONION_UPDATE_READY_PATH, 64 * 1024, &size);
  UpdateReady ready;
  const bool have_ready = text && update_chain_parse_ready(text, &ready);
  free(text);
  if (!have_ready || !update_chain_wanted(ONIONHEN_VERSION, &ready))
    return false; /* nothing newer staged: the common case, no more reads */

  UpdateAttempt attempt;
  text = (char *)read_file(ONION_UPDATE_ATTEMPT_PATH, 1024, &size);
  const bool have_attempt = text && update_chain_parse_attempt(text, &attempt);
  free(text);

  uint8_t pubkey[32];
  const bool have_key = onion_update_parse_pubkey(ONION_UPDATE_PUBKEY_HEX, pubkey);
  const bool skip = skip_requested();
  size_t elf_size = 0;
  uint8_t *elf = skip ? NULL
                      : read_file(ONION_UPDATE_ELF_PATH, ONION_UPDATE_MAX_BYTES,
                                  &elf_size);
  const UpdateChainInput input = {
      .own_version = ONIONHEN_VERSION,
      .ready = &ready,
      .elf = elf,
      .elf_size = elf_size,
      .pubkey = have_key ? pubkey : NULL,
      .skip = skip,
      .attempt = have_attempt ? &attempt : NULL,
      .previous_cut_short = onion_boot_guard_previous_cut_short(
          ONION_BOOT_STATE_PATH, ONION_BOOT_SESSION_PATH),
  };
  UpdateAttempt next;
  const char *why = "";
  const UpdateChainAction action = update_chain_decide(&input, &next, &why);
  LOG_INFO("update: staged %s: %s", ready.version, why);

  bool handed_over = false;
  switch (action) {
  case UPDATE_CHAIN_SEND:
    /* Written first: a start that brings the console down must still be
       counted against the staged build. */
    if (!write_attempt(&next)) {
      LOG_WARN("update: cannot record the attempt; starting this build");
      break;
    }
    handed_over = elfldr_remote_send_bytes_to(ELFLDR_REMOTE_PORT, elf, elf_size);
    if (handed_over)
      LOG_INFO("update: handed %s to the elfldr", ready.version);
    else
      LOG_WARN("update: the elfldr did not take %s; starting this build",
               ready.version);
    break;
  case UPDATE_CHAIN_PAUSE:
    (void)write_attempt(&next);
    onion_notify(0, "notify.update.retry_next", ready.version, ONIONHEN_VERSION);
    break;
  case UPDATE_CHAIN_REJECT:
    set_aside();
    onion_notify(0, "notify.update.rejected", ready.version, ONIONHEN_VERSION);
    break;
  case UPDATE_CHAIN_INVALID:
    set_aside();
    onion_notify(0, "notify.update.invalid", ready.version, ONIONHEN_VERSION);
    break;
  case UPDATE_CHAIN_NONE:
  default:
    break;
  }
  free(elf);
  return handed_over;
}
