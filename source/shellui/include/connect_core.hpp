/* Connect from PC & Phone: the pure parts (no Mono, no PS5 I/O), host-tested
   in util/tests/test_connect_core.cpp. Implementation: connect_core.cpp. */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

/* 1024..65535 and none of the ports AniketosHEN itself listens on. */
bool connect_port_allowed(long port);
/* "http://<address>:<port>/" */
std::string connect_url(const std::string &address, int port);
/* The address the card and the QR show: "<host>.local" while util announces
   a host name over mDNS, else the IP. */
std::string connect_address(const std::string &host, const std::string &ip);
/* The "Network name" setting: "" (automatic) or 1-40 of a-z, 0-9 and '-',
   not starting or ending with '-'. */
bool connect_hostname_valid(const std::string &name);
/* A PNG of `text` as a QR code (ECC medium, 2-module quiet zone, black on
   white), `module_px` pixels per module; *side gets the image's width and
   height. Empty (and *side 0) when it cannot be made. */
std::vector<uint8_t> connect_qr_png(const std::string &text, int module_px,
                                    int *side);
/* How the QR is drawn: dark modules shaded diagonally from `from` (top left)
   to `to` (bottom right), 0xRRGGBB; with a logo (RGBA, logo_side square)
   the error correction is HIGH and the logo sits on a white square in the
   middle. The picture is at most `max_side` pixels wide, with a `quiet`
   module white border and corners rounded by `corner` pixels (transparent
   outside). */
struct QrLook {
  uint32_t from = 0x000000;
  uint32_t to = 0x000000;
  const uint8_t *logo_rgba = nullptr;
  int logo_side = 0;
  int max_side = 296;
  int quiet = 2;
  int corner = 0;
};
std::vector<uint8_t> connect_qr_png(const std::string &text, const QrLook &look,
                                    int *side);
/* `rgb` (0xRRGGBB) darkened until a phone reads it on white as a QR's dark
   modules (relative luminance at most 0.3). */
uint32_t connect_qr_ink(uint32_t rgb);
/* "qr_<address>_<port>.png": a new name for each address, because the
   system caches pictures by path. */
std::string connect_qr_name(const std::string &address, int port);
