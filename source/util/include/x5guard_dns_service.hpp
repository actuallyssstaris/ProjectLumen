/* Toolbox > x5Guard > Built-in DNS: a small DNS server in the util daemon.
   It answers the names of the rules file itself (PlayStation servers get
   0.0.0.0) and passes every other request to the upstream servers, so the
   separate nanodns.elf payload is not needed. Off by default;
   LoadSettings() calls apply on every reload.

   One thread, at most four descriptors (two listeners, one upstream socket
   while a request is passed on, the log). Rules, packets and the port of
   nanoDNS: x5guard_dns.hpp. */
#pragma once

#include <onion/distribution.h>

#include <cstdint>
#include <string>

namespace onion::x5guard_dns {

/* Where the server listens and keeps its files; only tests change it. */
struct Service {
  uint16_t port = 53;
  uint16_t upstream_port = 53;
  std::string config_path = ONION_DIST_DATA_ROOT "/x5guard_dns.ini";
  /* copied to config_path when that is missing: the user's nanoDNS rules */
  std::string import_path = "/data/nanodns/nanodns.ini";
  std::string log_path = ONION_DIST_DATA_ROOT "/x5guard_dns.log";
  std::string status_path = ONION_DIST_DATA_ROOT "/x5guard_dns.json";
  bool notify = true;
  int port_retry_ms = 5000; /* how often a taken port is tried again */
};

} // namespace onion::x5guard_dns

/* Starts or stops the server; idempotent, returns within about half a
   second. The rules file is read at start: off and on again applies a
   change. When port 53 is taken (a nanodns.elf still running) it says so
   (toast, log, status) and takes over by itself once the port is free. */
void x5guard_dns_apply(bool enabled, const onion::x5guard_dns::Service &service = {});
/* {"state":"off|starting|running|busy|failed","bind":"127.0.0.1","port":53,
   "rules":N,"exceptions":N,"holder":"nanodns.elf"|"","error":errno,
   "requests":N,"blocked":N,"forwarded":N,"failed":N,"refused":N}; the same
   text is kept in status_path for the Toolbox page. */
std::string x5guard_dns_status_json();
