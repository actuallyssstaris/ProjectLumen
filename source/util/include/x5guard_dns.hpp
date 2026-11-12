/* x5Guard built-in DNS: the rules file, the name masks and the DNS packets.
   Pure (no sockets, no files); the server is x5guard_dns_service.cpp. Host
   test: util/tests/test_x5guard_dns.cpp.

   Ported from nanoDNS 0.4 (https://github.com/drakmor/nanoDNS),
   (c) Drakmor, GPL-3.0: the rules file format, the mask matching and the
   answers follow it, so a nanodns.ini works unchanged. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace onion::x5guard_dns {

constexpr size_t kMaxPacket = 4096; /* a UDP DNS message, EDNS included */
constexpr size_t kMaxName = 256;    /* text form with its NUL */
constexpr size_t kMaxUpstreams = 8;
constexpr size_t kMaxRules = 512; /* each of overrides and exceptions */
constexpr size_t kMaxWarnings = 32;
constexpr int kDefaultTimeoutMs = 1500;
constexpr int kMaxTimeoutMs = 10000;
constexpr uint32_t kOverrideTtl = 60;

constexpr uint16_t kTypeA = 1, kTypeAny = 255, kClassIn = 1;
constexpr uint16_t kRcodeServFail = 2;

struct Rule {
  std::string mask;     /* lower case, no trailing dot */
  uint8_t addr[4] = {}; /* the IPv4 address answered */
};

struct Config {
  std::vector<uint32_t> upstreams; /* IPv4, as in_addr.s_addr */
  std::vector<Rule> rules;
  std::vector<std::string> exceptions;
  int timeout_ms = kDefaultTimeoutMs; /* for one request, all servers together */
  uint32_t bind4 = 0;                 /* in_addr.s_addr; 127.0.0.1 unless set */
  bool bind6_on = true;
  uint8_t bind6[16] = {}; /* ::1 unless set */
  std::vector<std::string> warnings; /* "line N: ..." for the log */
};

/* The file written when there is none: nanoDNS's defaults. */
const char *default_config_text();
/* A rules file in nanoDNS's format ([general], [upstream], [overrides],
   [exceptions]). Never fails: a line it cannot use becomes a warning. The
   log, debug and quiet keys are accepted and unused. */
Config parse_config(std::string_view text);

/* Shell-style mask over a lower-case name: * ? [abc] [a-z] [!0-9] and \x.
   Linear in mask length times name length, whatever the mask. */
bool mask_match(const char *mask, const char *name);

struct Question {
  uint16_t id = 0;
  uint16_t flags = 0;
  uint16_t qtype = 0;
  uint16_t qclass = 0;
  size_t end = 0;            /* offset just past the question */
  char name[kMaxName] = ""; /* lower case, dotted, no trailing dot; bytes that
                                are not printable ASCII become '?' */
};

/* True for a standard query with exactly one question whose name is plain
   labels (no compression pointers: nothing precedes the first question).
   Everything else is refused: short or oversized packets, responses, other
   opcodes, labels past the end, names over 255 bytes. */
bool parse_query(const uint8_t *packet, size_t size, Question *out);

enum class Action { Forward, Override, NoData };
struct Decision {
  Action action = Action::Forward;
  const Rule *rule = nullptr; /* the override that matched */
};
/* An exception sends the name upstream; else the first matching override
   answers it: its address for A and ANY, an empty answer for every other
   type (so no AAAA or HTTPS record gets around it). */
Decision decide(const Config &config, const Question &question);

/* Responses to @query (already parsed into @question), written to @out
   (kMaxPacket bytes). Return the size, 0 when it does not fit. */
size_t build_override(const uint8_t *query, const Question &question,
                      const uint8_t addr[4], uint8_t *out, size_t cap);
/* No records; rcode 0 is "no data", kRcodeServFail a failed lookup. */
size_t build_empty(const uint8_t *query, const Question &question,
                   uint16_t rcode, uint8_t *out, size_t cap);

/* Whether @reply is an upstream's answer to @query: a response with the same
   id that repeats the question (an error may come without one). */
bool reply_matches(const uint8_t *query, const Question &question,
                   const uint8_t *reply, size_t reply_size);

const char *type_name(uint16_t qtype); /* "A", "AAAA", ... or "TYPE" */

} // namespace onion::x5guard_dns
