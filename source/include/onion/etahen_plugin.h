/* etaHEN .plugin files: a 29-byte header in front of a normal ELF.
 *
 *   "etaHEN_PLUGIN\0"  14 bytes
 *   "ABCD12345\0"      title ID: 4 letters, 5 digits
 *   "1.00\0"           version: digit, dot, two digits
 *
 * Format from etaHEN-Plugins (lib/make_plugin.py), GPL-3.0, LightningMods. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ONION_ETAHEN_PLUGIN_HEADER_SIZE 29

/* etaHEN's folders, read where they are (real paths; ShellUI uses its own
 * sandbox view). Same .auto_start marker as Lumen's payloads. */
#define ONION_ETAHEN_PAYLOAD_DIRS                                              \
  "/data/etaHEN/plugins", "/data/etaHEN/payloads",                             \
      "/mnt/usb0/etaHEN/plugins", "/mnt/usb1/etaHEN/plugins",                  \
      "/mnt/usb2/etaHEN/plugins", "/mnt/usb3/etaHEN/plugins"

typedef struct OnionEtahenPlugin {
  char title_id[10];
  char version[5];
  const uint8_t *elf;
  size_t elf_size;
} OnionEtahenPlugin;

static inline bool onion_etahen_plugin_parse(const uint8_t *buf, size_t size,
                                             OnionEtahenPlugin *out) {
  if (!buf || !out || size < ONION_ETAHEN_PLUGIN_HEADER_SIZE + 4)
    return false;
  if (memcmp(buf, "etaHEN_PLUGIN", 14) != 0)
    return false;
  const uint8_t *tid = buf + 14;
  const uint8_t *ver = buf + 24;
  for (int i = 0; i < 9; ++i) {
    const uint8_t c = tid[i];
    const bool ok = i < 4 ? ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
                          : (c >= '0' && c <= '9');
    if (!ok)
      return false;
  }
  if (tid[9] != '\0')
    return false;
  if (!(ver[0] >= '0' && ver[0] <= '9') || ver[1] != '.' ||
      !(ver[2] >= '0' && ver[2] <= '9') || !(ver[3] >= '0' && ver[3] <= '9') ||
      ver[4] != '\0')
    return false;
  const uint8_t *elf = buf + ONION_ETAHEN_PLUGIN_HEADER_SIZE;
  if (memcmp(elf, "\x7f" "ELF", 4) != 0)
    return false;
  memcpy(out->title_id, tid, 10);
  memcpy(out->version, ver, 5);
  out->elf = elf;
  out->elf_size = size - ONION_ETAHEN_PLUGIN_HEADER_SIZE;
  return true;
}

static inline bool onion_etahen_plugin_name(const char *name) {
  const size_t n = name ? strlen(name) : 0;
  return n > 7 && strcmp(name + n - 7, ".plugin") == 0;
}
