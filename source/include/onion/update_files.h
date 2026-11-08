/* Files of the automatic update (docs/update.md), shared by the unpacker (C,
 * frozen in players' loaders once released) and util.
 *
 * Every JSON file here carries "format":1. Readers accept any format >= 1 and
 * ignore fields they do not know; a later writer that changes what an
 * existing field means must give it a new name instead.
 */
#pragma once

#include <onion/distribution.h>

#define ONION_UPDATE_FORMAT 1

#define ONION_UPDATE_DIR ONION_DIST_DATA_ROOT "/update"
/* The staged build, written by util after its SHA-256 and signature checked
 * out. */
#define ONION_UPDATE_ELF_PATH ONION_UPDATE_DIR "/" ONION_DIST_NAME ".elf"
/* {"format","version","size","sha256","sig",...}: the staged build is ready. */
#define ONION_UPDATE_READY_PATH ONION_UPDATE_DIR "/ready.json"
/* {"format","version","count"}: written by the unpacker before it hands the
 * staged build over; util deletes it once that build reached "running". */
#define ONION_UPDATE_ATTEMPT_PATH ONION_UPDATE_DIR "/attempt"
/* ready.json of a build that did not start or did not verify, renamed by the
 * unpacker. util does not download that version again. */
#define ONION_UPDATE_REJECTED_PATH ONION_UPDATE_DIR "/rejected.json"
/* The version whose first chained start util announced. */
#define ONION_UPDATE_APPLIED_PATH ONION_UPDATE_DIR "/applied.txt"

/* A file of this name in ONION_DIST_DATA_ROOT or /mnt/usb<0-7>/AniketosHEN
 * stops the unpacker from starting the staged build. */
#define ONION_UPDATE_SKIP_NAME "skip_update"

/* Every AniketosHEN.elf carries "AniketosHEN version=<version>;" as plain
 * text: the unpacker only starts a staged build whose tag names the version
 * in ready.json, and the payload autostart skips any ELF with the prefix (a
 * copy of the HEN itself). */
#define ONION_HEN_VERSION_TAG_PREFIX ONION_DIST_NAME " version="

/* Largest staged build accepted. */
#define ONION_UPDATE_MAX_BYTES (64ull * 1024ull * 1024ull)

/* What a release signs: "AniketosHEN|<version>|<size>|<sha256 hex>". */
#define ONION_UPDATE_SIGNED_FORMAT ONION_DIST_NAME "|%s|%llu|%s"
