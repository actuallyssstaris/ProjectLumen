/* Host tests for x5Guard's built-in DNS: the rules file, the masks, DNS
   packets (malformed ones included) and the server itself over loopback
   with a fake upstream server. */
#include "test_harness.h"

#include "x5guard_dns.hpp"
#include "x5guard_dns_service.hpp"

#include <onion/log.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace onion::x5guard_dns;

namespace {

typedef std::vector<uint8_t> Bytes;

/* A standard query for @name ("a.b.c"), recursion desired. */
Bytes make_query(const char *name, uint16_t type, uint16_t id = 0x1234) {
  Bytes p = {uint8_t(id >> 8), uint8_t(id), 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0};
  for (const char *at = name; *at;) {
    const char *dot = std::strchr(at, '.');
    const size_t len = dot ? size_t(dot - at) : std::strlen(at);
    p.push_back(uint8_t(len));
    p.insert(p.end(), at, at + len);
    at += len + (dot ? 1 : 0);
  }
  p.insert(p.end(), {0, uint8_t(type >> 8), uint8_t(type), 0, 1});
  return p;
}

bool parses(const Bytes &p) {
  Question q;
  return parse_query(p.data(), p.size(), &q);
}

/* nanoDNS's matcher for masks of * ? and plain characters, to compare with. */
bool reference_match(const char *mask, const char *name) {
  if (*mask == '*') {
    for (;; ++name) {
      if (reference_match(mask + 1, name))
        return true;
      if (!*name)
        return false;
    }
  }
  if (!*name)
    return !*mask;
  if (*mask != '?' && *mask != *name)
    return false;
  return reference_match(mask + 1, name + 1);
}

int test_default_rules() {
  const Config config = parse_config(default_config_text());
  TEST_ASSERT_TRUE(config.warnings.empty());
  TEST_ASSERT_EQ_INT(8, int(config.rules.size()));
  TEST_ASSERT_EQ_INT(6, int(config.exceptions.size()));
  TEST_ASSERT_EQ_INT(3, int(config.upstreams.size()));
  TEST_ASSERT_EQ_INT(1500, config.timeout_ms);
  TEST_ASSERT_TRUE(config.bind4 == inet_addr("127.0.0.1"));
  TEST_ASSERT_TRUE(config.bind6_on && config.bind6[15] == 1);
  TEST_ASSERT_TRUE(config.upstreams[0] == inet_addr("1.1.1.1"));
  TEST_ASSERT_TRUE(config.rules[0].mask == "*.playstation.com");
  return 0;
}

int test_nanodns_file() {
  /* a nanodns.ini as users have it: its own keys, aliases, comments */
  const Config config = parse_config(
      "# NanoDNS configuration\r\n"
      "bind=0.0.0.0\n" /* general keys count before any section */
      "[General]\n"
      "log=/data/nanodns/nanodns.log\ndebug=0\nquiet=1\n"
      "bind6 = off\n"
      "[upstreams]\n"
      "dns=9.9.9.9   ; inline comment\n"
      "server=not-an-address\n"
      "timeout_ms=250\n"
      "[override]\n"
      "*.PlayStation.NET.=0.0.0.0\n"
      "*.rockstargames.com = 192.168.0.100 # LAN logger\n"
      "bad.example=999.1.1.1\n"
      "no-equals-sign\n"
      "[exception]\n"
      "Feature.API.playstation.com\n"
      "stun.*.playstation.net=ignored\n"
      "[unknown]\n"
      "x=y\n");
  TEST_ASSERT_TRUE(config.bind4 == inet_addr("0.0.0.0"));
  TEST_ASSERT_TRUE(!config.bind6_on);
  TEST_ASSERT_EQ_INT(1, int(config.upstreams.size()));
  TEST_ASSERT_TRUE(config.upstreams[0] == inet_addr("9.9.9.9"));
  TEST_ASSERT_EQ_INT(250, config.timeout_ms);
  TEST_ASSERT_EQ_INT(2, int(config.rules.size()));
  TEST_ASSERT_TRUE(config.rules[0].mask == "*.playstation.net");
  TEST_ASSERT_TRUE(config.rules[1].mask == "*.rockstargames.com");
  const uint8_t lan[4] = {192, 168, 0, 100};
  TEST_ASSERT_MEMEQ(lan, config.rules[1].addr, 4);
  TEST_ASSERT_EQ_INT(2, int(config.exceptions.size()));
  TEST_ASSERT_TRUE(config.exceptions[0] == "feature.api.playstation.com");
  TEST_ASSERT_TRUE(config.exceptions[1] == "stun.*.playstation.net");
  TEST_ASSERT_EQ_INT(2, int(config.warnings.size())); /* the server, bad.example */
  TEST_ASSERT_TRUE(config.warnings[0].find("line 10") == 0);
  return 0;
}

int test_rules_file_limits() {
  /* nothing usable: the built-in upstream servers, no rules */
  Config config = parse_config("[upstream]\nserver=nope\ntimeout_ms=-5\n");
  TEST_ASSERT_EQ_INT(3, int(config.upstreams.size()));
  TEST_ASSERT_EQ_INT(kDefaultTimeoutMs, config.timeout_ms);
  TEST_ASSERT_TRUE(config.rules.empty() && config.exceptions.empty());
  TEST_ASSERT_EQ_INT(kMaxTimeoutMs,
                     parse_config("[upstream]\ntimeout_ms=999999\n").timeout_ms);

  std::string many = "[upstream]\n";
  for (int i = 0; i < 12; ++i)
    many += "server=10.0.0." + std::to_string(i + 1) + "\n";
  many += "[overrides]\n";
  for (size_t i = 0; i < kMaxRules + 40; ++i)
    many += "h" + std::to_string(i) + ".example=10.0.0.1\n";
  many += std::string(300, 'a') + ".example=10.0.0.1\n"; /* longer than a name */
  many += "[exceptions]\n";
  for (size_t i = 0; i < kMaxRules + 5; ++i)
    many += "e" + std::to_string(i) + ".example\n";
  config = parse_config(many);
  TEST_ASSERT_EQ_INT(int(kMaxUpstreams), int(config.upstreams.size()));
  TEST_ASSERT_EQ_INT(int(kMaxRules), int(config.rules.size()));
  TEST_ASSERT_EQ_INT(int(kMaxRules), int(config.exceptions.size()));
  TEST_ASSERT_EQ_INT(int(kMaxWarnings), int(config.warnings.size()));

  /* no newline at the end, empty text, only junk */
  TEST_ASSERT_EQ_INT(1, int(parse_config("[overrides]\na.b=1.2.3.4").rules.size()));
  TEST_ASSERT_TRUE(parse_config("").rules.empty());
  TEST_ASSERT_TRUE(parse_config(std::string("[\0]=\n\n=\n[x", 11)).rules.empty());
  return 0;
}

int test_masks() {
  static const struct {
    const char *mask, *name;
    bool match;
  } kCases[] = {
      {"*.playstation.net", "ps5.np.playstation.net", true},
      {"*.playstation.net", "playstation.net", false},
      {"playstation.net", "playstation.net", true},
      {"*.playstation.net", "playstation.net.evil.example", false},
      {"*.playstation.com.*", "a.playstation.com.edgekey.net", true},
      {"stun.*.playstation.net", "stun.eu.playstation.net", true},
      {"stun.*.playstation.net", "stun.playstation.net", false},
      {"api??.test.local", "api01.test.local", true},
      {"api??.test.local", "api1.test.local", false},
      {"[ab]*.lab", "beta.lab", true},
      {"[ab]*.lab", "gamma.lab", false},
      {"h[0-9].x", "h7.x", true},
      {"h[0-9].x", "hz.x", false},
      {"h[!0-9].x", "hz.x", true},
      {"h[^0-9].x", "h7.x", false},
      {"h[]x].y", "h].y", true},   /* ']' first is a member */
      {"h[a\\]].y", "h].y", true}, /* escaped inside a class */
      {"h[a-", "h[a-", true},      /* never closed: plain text */
      {"a\\*b", "a*b", true},
      {"a\\*b", "axb", false},
      {"*", "", true},
      {"", "", true},
      {"", "a", false},
      {"a", "", false},
      {"**a**", "bab", true},
      {"*a*b*c", "xxaxxbxxc", true},
      {"*a*b*c", "xxaxxbxx", false},
  };
  for (const auto &c : kCases)
    if (mask_match(c.mask, c.name) != c.match)
      return onion_test_fail(__FILE__, __LINE__, "mask '%s' name '%s': want %d", c.mask,
                             c.name, c.match);

  /* the same answers as nanoDNS's matcher for every short mask and name */
  static const char kAlphabet[] = {'a', 'b', '*', '?'};
  char mask[6], name[6];
  for (int m = 0; m < 1024; ++m) {
    for (int n = 0; n < 243; ++n) {
      int mv = m, nv = n;
      for (int i = 0; i < 5; ++i, mv /= 4, nv /= 3) {
        mask[i] = kAlphabet[mv % 4];
        name[i] = "ab\0"[nv % 3]; /* a NUL ends the name early */
      }
      mask[5] = name[5] = '\0';
      if (mask_match(mask, name) != reference_match(mask, name))
        return onion_test_fail(__FILE__, __LINE__, "mask '%s' name '%s' differs", mask,
                               name);
    }
  }

  /* a mask of many stars against a long name ends quickly (nanoDNS's
     recursion would take ages here) */
  const std::string long_name(253, 'a');
  TEST_ASSERT_TRUE(!mask_match("*a*a*a*a*a*a*a*a*a*a*a*a*a*a*a*a*b", long_name.c_str()));
  return 0;
}

int test_parse_query() {
  Bytes p = make_query("PS5.np.PlayStation.net", 28, 0xBEEF);
  Question q;
  TEST_ASSERT_TRUE(parse_query(p.data(), p.size(), &q));
  TEST_ASSERT_STREQ("ps5.np.playstation.net", q.name);
  TEST_ASSERT_EQ_INT(0xBEEF, q.id);
  TEST_ASSERT_EQ_INT(28, q.qtype);
  TEST_ASSERT_EQ_INT(kClassIn, q.qclass);
  TEST_ASSERT_EQ_INT(int(p.size()), int(q.end));

  /* an EDNS record after the question is passed over */
  Bytes edns = p;
  edns[11] = 1;
  edns.insert(edns.end(), {0, 0, 41, 0x10, 0, 0, 0, 0, 0, 0, 0});
  TEST_ASSERT_TRUE(parse_query(edns.data(), edns.size(), &q));
  TEST_ASSERT_EQ_INT(int(p.size()), int(q.end));

  /* the root name */
  const Bytes root = make_query("", 2);
  TEST_ASSERT_TRUE(parse_query(root.data(), root.size(), &q));
  TEST_ASSERT_STREQ("", q.name);

  /* bytes that would break the log or the matching become '?' */
  Bytes odd = make_query("a\nb.c\x01" "d.e", 1);
  odd[13] = 0xFF;
  TEST_ASSERT_TRUE(parse_query(odd.data(), odd.size(), &q));
  TEST_ASSERT_STREQ("??b.c?d.e", q.name);
  Bytes dotted = make_query("aXb.c", 1);
  dotted[14] = '.'; /* a dot inside a label is not a label break */
  TEST_ASSERT_TRUE(parse_query(dotted.data(), dotted.size(), &q));
  TEST_ASSERT_STREQ("a?b.c", q.name);

  /* the longest name: 255 bytes on the wire */
  std::string longest;
  for (int i = 0; i < 3; ++i)
    longest += std::string(63, 'x') + ".";
  longest += std::string(61, 'y');
  const Bytes max = make_query(longest.c_str(), 1);
  TEST_ASSERT_TRUE(parse_query(max.data(), max.size(), &q));
  TEST_ASSERT_EQ_INT(253, int(std::strlen(q.name)));
  TEST_ASSERT_TRUE(!parses(make_query((longest + "y").c_str(), 1)));
  return 0;
}

int test_malformed_queries() {
  const Bytes good = make_query("example.com", 1);
  TEST_ASSERT_TRUE(parses(good));
  Question q;
  TEST_ASSERT_TRUE(!parse_query(nullptr, 64, &q));
  TEST_ASSERT_TRUE(!parse_query(good.data(), good.size(), nullptr));

  /* every shorter prefix: header, name or type cut off */
  for (size_t size = 0; size < good.size(); ++size)
    if (parse_query(good.data(), size, &q))
      return onion_test_fail(__FILE__, __LINE__, "accepted %zu of %zu bytes", size,
                             good.size());

  Bytes p = good;
  p[2] |= 0x80; /* a response */
  TEST_ASSERT_TRUE(!parses(p));
  p = good;
  p[2] |= 0x28; /* opcode 5, UPDATE */
  TEST_ASSERT_TRUE(!parses(p));
  for (int field : {5, 7, 9}) { /* no question / two, an answer, an authority */
    p = good;
    p[field] = field == 5 ? 0 : 1;
    TEST_ASSERT_TRUE(!parses(p));
    p[field] = 2;
    TEST_ASSERT_TRUE(!parses(p));
  }

  /* compression pointers: to itself (a loop), forward, backward into the header */
  for (uint8_t target : {uint8_t(12), uint8_t(14), uint8_t(0)}) {
    p = good;
    p[12] = 0xC0;
    p[13] = target;
    TEST_ASSERT_TRUE(!parses(p));
  }
  p = good;
  p[20] = 0xC0; /* a pointer after a real label */
  TEST_ASSERT_TRUE(!parses(p));
  for (uint8_t reserved : {uint8_t(0x40), uint8_t(0x80)}) {
    p = good;
    p[12] = reserved | 7;
    TEST_ASSERT_TRUE(!parses(p));
  }
  p = good;
  p[12] = 63; /* a label longer than the packet */
  TEST_ASSERT_TRUE(!parses(p));
  p = good;
  p[24] = 3; /* the end of the name overwritten: runs into the type */
  TEST_ASSERT_TRUE(!parses(p));

  Bytes huge = good;
  huge.resize(kMaxPacket + 1);
  TEST_ASSERT_TRUE(!parses(huge));
  huge.resize(kMaxPacket);
  TEST_ASSERT_TRUE(parses(huge));

  /* noise never reads outside the packet (the buffer is exactly its size) */
  unsigned seed = 12345;
  for (int round = 0; round < 20000; ++round) {
    seed = seed * 1103515245u + 12345u;
    const size_t size = (seed >> 16) % 80;
    Bytes noise(size);
    for (uint8_t &byte : noise) {
      seed = seed * 1103515245u + 12345u;
      byte = uint8_t(seed >> 16);
    }
    if (size >= 12 && (round & 1)) { /* half of them get a sane header */
      std::memcpy(noise.data(), good.data(), 12);
    }
    if (parse_query(noise.data(), noise.size(), &q))
      TEST_ASSERT_TRUE(q.end <= size && std::strlen(q.name) < kMaxName);
  }
  return 0;
}

int test_decisions() {
  const Config config = parse_config(default_config_text());
  auto action = [&config](const char *name, uint16_t type, uint16_t qclass = 1) {
    Bytes p = make_query(name, type);
    p[p.size() - 1] = uint8_t(qclass);
    Question q;
    return parse_query(p.data(), p.size(), &q) ? decide(config, q).action
                                               : Action::Forward;
  };
  TEST_ASSERT_TRUE(action("ps5.np.playstation.net", 1) == Action::Override);
  TEST_ASSERT_TRUE(action("PS5.NP.PLAYSTATION.NET", 255) == Action::Override);
  TEST_ASSERT_TRUE(action("fuk01.ps5.update.playstation.net", 28) == Action::NoData);
  TEST_ASSERT_TRUE(action("playstation.com", 65) == Action::NoData);
  TEST_ASSERT_TRUE(action("a.playstation.com.akadns.net", 1) == Action::Override);
  TEST_ASSERT_TRUE(action("psndl.net", 1) == Action::Override);
  /* exceptions win over the overrides */
  TEST_ASSERT_TRUE(action("feature.api.playstation.com", 1) == Action::Forward);
  TEST_ASSERT_TRUE(action("stun.eu.playstation.net", 1) == Action::Forward);
  /* other names, other classes */
  TEST_ASSERT_TRUE(action("git.etawen.dev", 1) == Action::Forward);
  TEST_ASSERT_TRUE(action("notplaystation.net", 1) == Action::Forward);
  TEST_ASSERT_TRUE(action("ps5.np.playstation.net", 1, 3) == Action::Forward);
  return 0;
}

int test_responses() {
  const Bytes p = make_query("ps5.np.playstation.net", 1, 0xA1B2);
  Question q;
  TEST_ASSERT_TRUE(parse_query(p.data(), p.size(), &q));
  uint8_t out[kMaxPacket];
  const uint8_t addr[4] = {10, 1, 2, 3};

  const size_t size = build_override(p.data(), q, addr, out, sizeof(out));
  TEST_ASSERT_EQ_INT(int(p.size() + 16), int(size));
  TEST_ASSERT_MEMEQ(p.data() + 12, out + 12, p.size() - 12); /* the question */
  const uint8_t header[12] = {0xA1, 0xB2, 0x81, 0x80, 0, 1, 0, 1, 0, 0, 0, 0};
  TEST_ASSERT_MEMEQ(header, out, 12);
  const uint8_t record[16] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 10, 1, 2, 3};
  TEST_ASSERT_MEMEQ(record, out + p.size(), 16);
  TEST_ASSERT_EQ_INT(0, int(build_override(p.data(), q, addr, out, p.size() + 15)));

  TEST_ASSERT_EQ_INT(int(p.size()),
                     int(build_empty(p.data(), q, kRcodeServFail, out, sizeof(out))));
  const uint8_t failed[12] = {0xA1, 0xB2, 0x81, 0x82, 0, 1, 0, 0, 0, 0, 0, 0};
  TEST_ASSERT_MEMEQ(failed, out, 12);
  TEST_ASSERT_EQ_INT(0, int(build_empty(p.data(), q, 0, out, p.size() - 1)));

  /* what an upstream server may send back */
  Bytes reply = p;
  reply[2] = 0x81;
  reply[3] = 0x80;
  TEST_ASSERT_TRUE(reply_matches(p.data(), q, reply.data(), reply.size()));
  Bytes other = reply;
  other[13] ^= 0x20; /* the same name in another case */
  TEST_ASSERT_TRUE(reply_matches(p.data(), q, other.data(), other.size()));
  other = reply;
  other[0] ^= 1; /* another id */
  TEST_ASSERT_TRUE(!reply_matches(p.data(), q, other.data(), other.size()));
  other = reply;
  other[2] = 0x01; /* a query, not a response */
  TEST_ASSERT_TRUE(!reply_matches(p.data(), q, other.data(), other.size()));
  other = reply;
  other[14] = 'x'; /* another name */
  TEST_ASSERT_TRUE(!reply_matches(p.data(), q, other.data(), other.size()));
  other = reply;
  other[other.size() - 3] = 28; /* another type */
  TEST_ASSERT_TRUE(!reply_matches(p.data(), q, other.data(), other.size()));
  TEST_ASSERT_TRUE(!reply_matches(p.data(), q, reply.data(), reply.size() - 1));
  TEST_ASSERT_TRUE(!reply_matches(p.data(), q, reply.data(), 11));
  /* an error without the question is an answer; a success without it is not */
  Bytes bare(reply.begin(), reply.begin() + 12);
  bare[5] = 0;
  TEST_ASSERT_TRUE(!reply_matches(p.data(), q, bare.data(), bare.size()));
  bare[3] = 0x81;
  TEST_ASSERT_TRUE(reply_matches(p.data(), q, bare.data(), bare.size()));
  return 0;
}

/* ---- the server over loopback ------------------------------------------- */

int udp_socket(uint16_t *port) {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = inet_addr("127.0.0.1");
  addr.sin_port = htons(*port);
  if (fd < 0 || bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
    if (fd >= 0)
      close(fd);
    return -1;
  }
  socklen_t size = sizeof(addr);
  getsockname(fd, reinterpret_cast<sockaddr *>(&addr), &size);
  *port = ntohs(addr.sin_port);
  return fd;
}

void send_to(int fd, uint16_t port, const Bytes &packet) {
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = inet_addr("127.0.0.1");
  to.sin_port = htons(port);
  sendto(fd, packet.data(), packet.size(), 0, reinterpret_cast<sockaddr *>(&to),
         sizeof(to));
}

/* The next datagram within @wait_ms (empty when none); @from = its sender. */
Bytes receive(int fd, int wait_ms, sockaddr_in *from = nullptr) {
  pollfd p{fd, POLLIN, 0};
  if (poll(&p, 1, wait_ms) <= 0)
    return {};
  Bytes packet(kMaxPacket);
  sockaddr_in sender{};
  socklen_t size = sizeof(sender);
  const ssize_t got = recvfrom(fd, packet.data(), packet.size(), 0,
                               reinterpret_cast<sockaddr *>(&sender), &size);
  packet.resize(got > 0 ? size_t(got) : 0);
  if (from)
    *from = sender;
  return packet;
}

int open_descriptors() {
  int count = 0;
  for (int fd = 0; fd < 1024; ++fd)
    count += fcntl(fd, F_GETFD) != -1;
  return count;
}

std::string slurp(const std::string &path) {
  std::string text;
  if (FILE *file = fopen(path.c_str(), "rb")) {
    char buf[4096];
    for (size_t got; (got = fread(buf, 1, sizeof(buf), file)) > 0;)
      text.append(buf, got);
    fclose(file);
  }
  return text;
}

void spit(const std::string &path, const std::string &text) {
  if (FILE *file = fopen(path.c_str(), "wb")) {
    fwrite(text.data(), 1, text.size(), file);
    fclose(file);
  }
}

/* Both the daemon's answer and the file the Toolbox reads say @state. */
bool wait_state(const char *state, const std::string &status_path) {
  const std::string want = std::string("\"state\":\"") + state + "\"";
  for (int i = 0; i < 300; ++i) {
    if (x5guard_dns_status_json().find(want) != std::string::npos &&
        slurp(status_path).find(want) != std::string::npos)
      return true;
    usleep(10 * 1000);
  }
  fprintf(stderr, "    status: %s\n    file: %s\n", x5guard_dns_status_json().c_str(),
          slurp(status_path).c_str());
  return false;
}

int test_server() {
  char dir_template[] = "/tmp/x5guard-dns-XXXXXX";
  const char *made = mkdtemp(dir_template);
  TEST_ASSERT_TRUE(made != nullptr);
  const std::string dir = made;
  LOG_INFO("x5guard_dns server test in %s", made); /* the log opens its file now */
  const int descriptors_before = open_descriptors();

  uint16_t upstream_port = 0, port = 0, client_port = 0;
  const int upstream = udp_socket(&upstream_port);
  const int client = udp_socket(&client_port);
  int holder = udp_socket(&port); /* a free port, held like a second DNS server */
  TEST_ASSERT_TRUE(upstream >= 0 && client >= 0 && holder >= 0);

  Service service;
  service.port = port;
  service.upstream_port = upstream_port;
  service.config_path = dir + "/x5guard_dns.ini";
  service.import_path = dir + "/nanodns.ini";
  service.log_path = dir + "/x5guard_dns.log";
  service.status_path = dir + "/x5guard_dns.json";
  service.notify = false;
  service.port_retry_ms = 100;
  /* the user's nanoDNS rules: taken over when ours do not exist yet */
  const std::string rules = "[general]\nbind=127.0.0.1\nbind6=off\n"
                            "[upstream]\nserver=127.0.0.1\ntimeout_ms=400\n"
                            "[overrides]\n*.playstation.net=0.0.0.0\n"
                            "lan.example=10.1.2.3\n"
                            "[exceptions]\nena.net.playstation.net\n";
  spit(service.import_path, rules);

  /* the port is taken: reported, not fatal */
  x5guard_dns_apply(true, service);
  TEST_ASSERT_TRUE(wait_state("busy", service.status_path));
  TEST_ASSERT_TRUE(slurp(service.config_path) == rules);
  /* ... and taken over once it is free */
  close(holder);
  TEST_ASSERT_TRUE(wait_state("running", service.status_path));
  TEST_ASSERT_TRUE(x5guard_dns_status_json().find("\"rules\":2,\"exceptions\":1") !=
                   std::string::npos);
  x5guard_dns_apply(true, service); /* already running: nothing happens */

  /* a blocked name: answered here, the upstream server never sees it */
  Bytes query = make_query("ps5.np.playstation.net", 1, 0x1111);
  send_to(client, port, query);
  Bytes reply = receive(client, 2000);
  TEST_ASSERT_EQ_INT(int(query.size() + 16), int(reply.size()));
  TEST_ASSERT_TRUE(reply[0] == 0x11 && reply[3] == 0x80 && reply[7] == 1);
  const uint8_t zero[4] = {0, 0, 0, 0};
  TEST_ASSERT_MEMEQ(zero, reply.data() + reply.size() - 4, 4);

  query = make_query("lan.example", 1, 0x2222);
  send_to(client, port, query);
  reply = receive(client, 2000);
  const uint8_t lan[4] = {10, 1, 2, 3};
  TEST_ASSERT_TRUE(reply.size() > 4);
  TEST_ASSERT_MEMEQ(lan, reply.data() + reply.size() - 4, 4);

  query = make_query("ps5.np.playstation.net", 28, 0x3333); /* AAAA: no record */
  send_to(client, port, query);
  reply = receive(client, 2000);
  TEST_ASSERT_EQ_INT(int(query.size()), int(reply.size()));
  TEST_ASSERT_TRUE(reply[3] == 0x80 && reply[7] == 0);
  TEST_ASSERT_TRUE(receive(upstream, 100).empty());

  /* an exception goes upstream; a datagram that is not the answer is skipped */
  query = make_query("ena.net.playstation.net", 1, 0x4444);
  send_to(client, port, query);
  sockaddr_in asker{};
  Bytes seen = receive(upstream, 2000, &asker);
  TEST_ASSERT_TRUE(seen == query);
  Bytes answer = query;
  answer[2] = 0x81;
  answer[3] = 0x80;
  answer[7] = 1;
  answer.insert(answer.end(), {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 1, 0, 0, 4, 93, 184, 216, 34});
  Bytes stray = answer;
  stray[1] ^= 0xFF;
  sendto(upstream, stray.data(), stray.size(), 0, reinterpret_cast<sockaddr *>(&asker),
         sizeof(asker));
  sendto(upstream, answer.data(), answer.size(), 0,
         reinterpret_cast<sockaddr *>(&asker), sizeof(asker));
  reply = receive(client, 2000);
  TEST_ASSERT_TRUE(reply == answer);

  /* no upstream server answers: a failure after the time budget, no hang */
  query = make_query("slow.example", 1, 0x5555);
  send_to(client, port, query);
  TEST_ASSERT_TRUE(receive(upstream, 2000) == query);
  reply = receive(client, 2000);
  TEST_ASSERT_EQ_INT(int(query.size()), int(reply.size()));
  TEST_ASSERT_EQ_INT(kRcodeServFail, reply[3] & 0x0F);

  /* malformed packets get no answer and the server keeps serving */
  send_to(client, port, Bytes{1, 2, 3, 4, 5});
  Bytes looped = make_query("x.example", 1);
  looped[12] = 0xC0;
  looped[13] = 12;
  send_to(client, port, looped);
  Bytes echo = make_query("x.example", 1);
  echo[2] |= 0x80; /* a response sent to the server */
  send_to(client, port, echo);
  send_to(client, port, Bytes(kMaxPacket + 200, 0));
  TEST_ASSERT_TRUE(receive(client, 300).empty());
  query = make_query("fuk01.ps5.update.playstation.net", 1, 0x6666);
  send_to(client, port, query);
  TEST_ASSERT_EQ_INT(int(query.size() + 16), int(receive(client, 2000).size()));

  const std::string status = x5guard_dns_status_json();
  TEST_ASSERT_TRUE(status.find("\"requests\":6,\"blocked\":4,\"forwarded\":1,"
                               "\"failed\":1,\"refused\":4") != std::string::npos);

  /* off: the port is free again and nothing is left open */
  x5guard_dns_apply(false, service);
  TEST_ASSERT_TRUE(x5guard_dns_status_json().find("\"state\":\"off\"") !=
                   std::string::npos);
  TEST_ASSERT_TRUE(slurp(service.status_path).find("\"state\":\"off\"") !=
                   std::string::npos);
  holder = udp_socket(&port);
  TEST_ASSERT_TRUE(holder >= 0);
  close(holder);
  const std::string log = slurp(service.log_path);
  TEST_ASSERT_TRUE(log.find("A ps5.np.playstation.net -> 0.0.0.0 (*.playstation.net)") !=
                   std::string::npos);
  TEST_ASSERT_TRUE(log.find("AAAA ps5.np.playstation.net -> no record") !=
                   std::string::npos);
  TEST_ASSERT_TRUE(log.find("A ena.net.playstation.net via 127.0.0.1: rcode 0, 1 answers") !=
                   std::string::npos);
  TEST_ASSERT_TRUE(log.find("A slow.example failed") != std::string::npos);

  /* on again with a changed rules file: the new rules count */
  spit(service.config_path, rules + "extra.example\n");
  x5guard_dns_apply(true, service);
  TEST_ASSERT_TRUE(wait_state("running", service.status_path));
  TEST_ASSERT_TRUE(x5guard_dns_status_json().find("\"exceptions\":2,") !=
                   std::string::npos);
  x5guard_dns_apply(false, service);
  x5guard_dns_apply(false, service);

  close(upstream);
  close(client);
  TEST_ASSERT_EQ_INT(descriptors_before, open_descriptors());
  for (const char *name : {"/x5guard_dns.ini", "/nanodns.ini", "/x5guard_dns.log",
                           "/x5guard_dns.json"})
    unlink((dir + name).c_str());
  rmdir(dir.c_str());
  return 0;
}

} // namespace

extern "C" int test_x5guard_dns_suite(void) {
  int failures = 0;
  failures += onion_test_run("x5guard_dns.default_rules", test_default_rules);
  failures += onion_test_run("x5guard_dns.nanodns_file", test_nanodns_file);
  failures += onion_test_run("x5guard_dns.rules_file_limits", test_rules_file_limits);
  failures += onion_test_run("x5guard_dns.masks", test_masks);
  failures += onion_test_run("x5guard_dns.parse_query", test_parse_query);
  failures += onion_test_run("x5guard_dns.malformed_queries", test_malformed_queries);
  failures += onion_test_run("x5guard_dns.decisions", test_decisions);
  failures += onion_test_run("x5guard_dns.responses", test_responses);
  failures += onion_test_run("x5guard_dns.server", test_server);
  return failures;
}
