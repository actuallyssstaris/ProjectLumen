/* x5Guard built-in DNS: rules file, masks and packets (x5guard_dns.hpp).

   Ported from nanoDNS 0.4 (https://github.com/drakmor/nanoDNS),
   (c) Drakmor, GPL-3.0. Changed for AniketosHEN: packets are checked more
   strictly (only standard one-question queries, no compression pointers in
   the question, name length), the mask matcher does not recurse, and an
   upstream reply must repeat the question.

   This program is free software; you can redistribute it and/or modify it
   under the terms of the GNU General Public License as published by the
   Free Software Foundation; either version 3, or (at your option) any
   later version. */
#include "x5guard_dns.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <cstdlib>
#include <cstring>

namespace onion::x5guard_dns {
namespace {

constexpr const char kDefaultConfig[] =
    "# x5Guard built-in DNS (Toolbox > x5Guard > Built-in DNS).\n"
    "# Same format as nanoDNS's nanodns.ini. Turn the switch off and on\n"
    "# after a change.\n"
    "#\n"
    "# [general]\n"
    "# bind=<IPv4>       0.0.0.0 listens on every network interface\n"
    "# bind6=<IPv6>|off  :: listens on every interface, off = no IPv6\n"
    "#\n"
    "# [upstream]\n"
    "# server=<IPv4>     tried in order until one answers\n"
    "# timeout_ms=<n>    for one request, all servers together\n"
    "#\n"
    "# [overrides]\n"
    "# <mask>=<IPv4>     masks: *.example.com, api??.test.local, [ab]*.lab\n"
    "#\n"
    "# [exceptions]\n"
    "# one name or mask per line; these skip the overrides\n"
    "\n"
    "[general]\n"
    "bind=127.0.0.1\n"
    "bind6=::1\n"
    "\n"
    "[upstream]\n"
    "server=1.1.1.1\n"
    "server=8.8.8.8\n"
    "server=77.88.8.8\n"
    "timeout_ms=1500\n"
    "\n"
    "[overrides]\n"
    "*.playstation.com=0.0.0.0\n"
    "*.playstation.com.*=0.0.0.0\n"
    "playstation.com=0.0.0.0\n"
    "*.playstation.net=0.0.0.0\n"
    "*.playstation.net.*=0.0.0.0\n"
    "*.psndl.net=0.0.0.0\n"
    "playstation.net=0.0.0.0\n"
    "psndl.net=0.0.0.0\n"
    "# *.example.com=192.168.0.10\n"
    "# exact.host.local=10.0.0.42\n"
    "\n"
    "[exceptions]\n"
    "feature.api.playstation.com\n"
    "*.stun.playstation.net\n"
    "stun.*.playstation.net\n"
    "ena.net.playstation.net\n"
    "post.net.playstation.net\n"
    "gst.prod.dl.playstation.net\n"
    "# auth.api.playstation.net\n"
    "# *.allowed.playstation.net\n";

constexpr const char *kBuiltinUpstreams[] = {"1.1.1.1", "8.8.8.8", "77.88.8.8"};

uint16_t u16(const uint8_t *p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
void put16(uint8_t *p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v >> 8);
  p[1] = static_cast<uint8_t>(v);
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string_view trim(std::string_view s) {
  while (!s.empty() && space(s.front()))
    s.remove_prefix(1);
  while (!s.empty() && space(s.back()))
    s.remove_suffix(1);
  return s;
}

bool same(std::string_view a, const char *b) {
  const size_t n = std::strlen(b);
  if (a.size() != n)
    return false;
  for (size_t i = 0; i < n; ++i)
    if (lower(a[i]) != b[i])
      return false;
  return true;
}

/* Lower case, no trailing dots; "" when it is longer than a name can be. */
std::string normalized(std::string_view mask) {
  while (!mask.empty() && mask.back() == '.')
    mask.remove_suffix(1);
  if (mask.size() >= kMaxName)
    return {};
  std::string out(mask);
  for (char &c : out)
    c = lower(c);
  return out;
}

bool ipv4(std::string_view text, void *out) {
  const std::string z(text);
  return inet_pton(AF_INET, z.c_str(), out) == 1;
}

void warn(Config &config, size_t line, const char *what, std::string_view value) {
  if (config.warnings.size() >= kMaxWarnings)
    return;
  config.warnings.push_back("line " + std::to_string(line) + ": " + what + " '" +
                            std::string(value.substr(0, 80)) + "'");
}

void general_key(Config &config, size_t line, std::string_view key,
                 std::string_view value) {
  if (same(key, "bind")) {
    if (!ipv4(value, &config.bind4))
      warn(config, line, "bind is not an IPv4 address", value);
  } else if (same(key, "bind6")) {
    if (same(value, "off") || same(value, "disabled") || same(value, "none") ||
        same(value, "no") || same(value, "false") || same(value, "0")) {
      config.bind6_on = false;
    } else if (inet_pton(AF_INET6, std::string(value).c_str(), config.bind6) == 1) {
      config.bind6_on = true;
    } else {
      warn(config, line, "bind6 is not an IPv6 address", value);
    }
  }
  /* log, debug, quiet: nanoDNS's own; the HEN has its log and its switch */
}

/* One mask character (or class) against @c; @used = mask bytes it took. */
bool match_one(const char *mask, unsigned char c, size_t *used) {
  *used = 1;
  if (*mask == '?')
    return true;
  if (*mask == '\\' && mask[1]) {
    *used = 2;
    return static_cast<unsigned char>(mask[1]) == c;
  }
  if (*mask != '[')
    return static_cast<unsigned char>(*mask) == c;

  const char *p = mask + 1;
  bool negate = false, matched = false;
  if (*p == '!' || *p == '^') {
    negate = true;
    ++p;
  }
  if (*p == ']') { /* a ']' right after the opening is a member */
    matched = c == ']';
    ++p;
  }
  while (*p && *p != ']') {
    auto member = [&p]() -> unsigned char {
      if (*p == '\\' && p[1]) {
        p += 2;
        return static_cast<unsigned char>(p[-1]);
      }
      return static_cast<unsigned char>(*p++);
    };
    const unsigned char first = member();
    unsigned char last = first;
    if (*p == '-' && p[1] && p[1] != ']') {
      ++p;
      last = member();
    }
    if (c >= first && c <= last)
      matched = true;
  }
  if (*p != ']') /* never closed: a plain '[' */
    return c == '[';
  *used = static_cast<size_t>(p + 1 - mask);
  return matched != negate;
}

} // namespace

const char *default_config_text() { return kDefaultConfig; }

Config parse_config(std::string_view text) {
  enum class Section { None, General, Upstream, Overrides, Exceptions };
  Config config;
  inet_pton(AF_INET, "127.0.0.1", &config.bind4);
  inet_pton(AF_INET6, "::1", config.bind6);

  Section section = Section::None;
  size_t line_no = 0;
  while (!text.empty()) {
    const size_t eol = text.find('\n');
    std::string_view line = trim(text.substr(0, eol));
    text.remove_prefix(eol == std::string_view::npos ? text.size() : eol + 1);
    ++line_no;
    if (line.empty() || line[0] == '#' || line[0] == ';')
      continue;
    if (line[0] == '[') {
      const size_t close = line.find(']');
      if (close == std::string_view::npos)
        continue;
      const std::string_view name = trim(line.substr(1, close - 1));
      section = same(name, "general") || same(name, "settings")    ? Section::General
                : same(name, "upstream") || same(name, "upstreams") ? Section::Upstream
                : same(name, "override") || same(name, "overrides") ? Section::Overrides
                : same(name, "exception") || same(name, "exceptions")
                    ? Section::Exceptions
                    : Section::None;
      continue;
    }
    line = trim(line.substr(0, line.find_first_of("#;"))); /* inline comment */
    if (line.empty())
      continue;

    const size_t eq = line.find('=');
    const std::string_view key = trim(line.substr(0, eq));
    if (section == Section::Exceptions) {
      const std::string mask = normalized(key);
      if (mask.empty())
        continue;
      if (config.exceptions.size() >= kMaxRules)
        warn(config, line_no, "too many exceptions, ignored", key);
      else
        config.exceptions.push_back(mask);
      continue;
    }
    if (eq == std::string_view::npos)
      continue;
    const std::string_view value = trim(line.substr(eq + 1));
    if (key.empty() || value.empty())
      continue;

    if (section == Section::General || section == Section::None) {
      general_key(config, line_no, key, value);
    } else if (section == Section::Upstream) {
      if (same(key, "server") || same(key, "dns")) {
        uint32_t addr = 0;
        if (!ipv4(value, &addr))
          warn(config, line_no, "upstream server is not an IPv4 address", value);
        else if (config.upstreams.size() >= kMaxUpstreams)
          warn(config, line_no, "too many upstream servers, ignored", value);
        else
          config.upstreams.push_back(addr);
      } else if (same(key, "timeout_ms")) {
        char *end = nullptr;
        const std::string z(value);
        const long ms = std::strtol(z.c_str(), &end, 10);
        if (end == z.c_str() || *end || ms <= 0)
          warn(config, line_no, "timeout_ms is not a positive number", value);
        else
          config.timeout_ms = ms > kMaxTimeoutMs ? kMaxTimeoutMs : static_cast<int>(ms);
      }
    } else { /* overrides */
      Rule rule;
      rule.mask = normalized(key);
      if (rule.mask.empty() || !ipv4(value, rule.addr))
        warn(config, line_no, "override is not <mask>=<IPv4>", line);
      else if (config.rules.size() >= kMaxRules)
        warn(config, line_no, "too many overrides, ignored", key);
      else
        config.rules.push_back(rule);
    }
  }

  if (config.upstreams.empty())
    for (const char *server : kBuiltinUpstreams) {
      uint32_t addr = 0;
      inet_pton(AF_INET, server, &addr);
      config.upstreams.push_back(addr);
    }
  return config;
}

bool mask_match(const char *mask, const char *name) {
  /* where to try again after the last '*': one step further into the name */
  const char *retry_mask = nullptr, *retry_name = nullptr;
  while (*name) {
    if (*mask == '*') {
      while (*mask == '*')
        ++mask;
      if (!*mask)
        return true;
      retry_mask = mask;
      retry_name = name;
      continue;
    }
    size_t used = 0;
    if (*mask && match_one(mask, static_cast<unsigned char>(*name), &used)) {
      mask += used;
      ++name;
      continue;
    }
    if (!retry_mask)
      return false;
    mask = retry_mask;
    name = ++retry_name;
  }
  while (*mask == '*')
    ++mask;
  return !*mask;
}

bool parse_query(const uint8_t *packet, size_t size, Question *out) {
  if (!packet || !out || size < 12 || size > kMaxPacket)
    return false;
  Question q;
  q.id = u16(packet);
  q.flags = u16(packet + 2);
  /* a query (QR 0) with opcode 0, one question and no records before the
     additional section (EDNS lives there and is passed on untouched) */
  if ((q.flags & 0xF800) != 0 || u16(packet + 4) != 1 || u16(packet + 6) != 0 ||
      u16(packet + 8) != 0)
    return false;

  size_t at = 12, len_out = 0;
  for (;;) {
    if (at >= size)
      return false;
    const size_t len = packet[at++];
    if (len == 0)
      break;
    /* 0xC0 is a compression pointer, 0x40 and 0x80 are reserved */
    if ((len & 0xC0) != 0 || at + len > size)
      return false;
    if (at - 12 + len + 1 > 255) /* RFC 1035: a name is at most 255 bytes */
      return false;
    if (len_out)
      q.name[len_out++] = '.';
    for (size_t i = 0; i < len; ++i) {
      const char c = lower(static_cast<char>(packet[at + i]));
      q.name[len_out++] = c < 0x21 || c > 0x7E || c == '.' ? '?' : c;
    }
    at += len;
  }
  q.name[len_out] = '\0';
  if (at + 4 > size)
    return false;
  q.qtype = u16(packet + at);
  q.qclass = u16(packet + at + 2);
  q.end = at + 4;
  *out = q;
  return true;
}

Decision decide(const Config &config, const Question &question) {
  if (question.qclass != kClassIn)
    return {};
  for (const std::string &mask : config.exceptions)
    if (mask_match(mask.c_str(), question.name))
      return {};
  for (const Rule &rule : config.rules)
    if (mask_match(rule.mask.c_str(), question.name))
      return {question.qtype == kTypeA || question.qtype == kTypeAny
                  ? Action::Override
                  : Action::NoData,
              &rule};
  return {};
}

size_t build_empty(const uint8_t *query, const Question &question, uint16_t rcode,
                   uint8_t *out, size_t cap) {
  if (question.end < 12 || cap < question.end)
    return 0;
  std::memcpy(out, query, question.end);
  /* response, recursion desired as asked, recursion available */
  put16(out + 2, static_cast<uint16_t>(0x8000 | (question.flags & 0x0100) | 0x0080 |
                                       (rcode & 0x000F)));
  put16(out + 4, 1);
  put16(out + 6, 0);
  put16(out + 8, 0);
  put16(out + 10, 0);
  return question.end;
}

size_t build_override(const uint8_t *query, const Question &question,
                      const uint8_t addr[4], uint8_t *out, size_t cap) {
  if (cap < question.end + 16 || !build_empty(query, question, 0, out, cap))
    return 0;
  put16(out + 6, 1);
  uint8_t *rr = out + question.end;
  put16(rr, 0xC00C); /* the name of the question */
  put16(rr + 2, kTypeA);
  put16(rr + 4, kClassIn);
  put16(rr + 6, 0);
  put16(rr + 8, static_cast<uint16_t>(kOverrideTtl));
  put16(rr + 10, 4);
  std::memcpy(rr + 12, addr, 4);
  return question.end + 16;
}

bool reply_matches(const uint8_t *query, const Question &question,
                   const uint8_t *reply, size_t reply_size) {
  if (!reply || reply_size < 12 || reply_size > kMaxPacket)
    return false;
  const uint16_t flags = u16(reply + 2);
  if (u16(reply) != question.id || !(flags & 0x8000))
    return false;
  const uint16_t questions = u16(reply + 4);
  if (questions == 0) /* e.g. FORMERR to a query the server could not read */
    return (flags & 0x000F) != 0;
  if (questions != 1 || reply_size < question.end)
    return false;
  const size_t name_end = question.end - 4;
  for (size_t i = 12; i < name_end; ++i)
    if (lower(static_cast<char>(reply[i])) != lower(static_cast<char>(query[i])))
      return false;
  return std::memcmp(reply + name_end, query + name_end, 4) == 0;
}

const char *type_name(uint16_t qtype) {
  switch (qtype) {
  case 1: return "A";
  case 2: return "NS";
  case 5: return "CNAME";
  case 6: return "SOA";
  case 12: return "PTR";
  case 15: return "MX";
  case 16: return "TXT";
  case 28: return "AAAA";
  case 33: return "SRV";
  case 64: return "SVCB";
  case 65: return "HTTPS";
  case 255: return "ANY";
  default: return "TYPE";
  }
}

} // namespace onion::x5guard_dns
