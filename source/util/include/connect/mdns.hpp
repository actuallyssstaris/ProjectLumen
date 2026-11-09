/* Multicast DNS (RFC 6762) and DNS-SD (RFC 6763) for the Connect server:
   the console answers for <host>.local and _aniketos._tcp.local and finds
   the other consoles. Pure: packets in and out, no sockets (the responder
   thread is connect/api/consoles.cpp). Host test: util/tests/test_connect_mdns.cpp. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace web::mdns {

constexpr uint16_t kTypeA = 1, kTypePtr = 12, kTypeTxt = 16, kTypeSrv = 33, kTypeAny = 255;
constexpr const char *kService = "_aniketos._tcp.local";
constexpr const char *kServices = "_services._dns-sd._udp.local";
constexpr uint32_t kTtl = 120; /* every record: a silent console expires in 2 min */
constexpr size_t kMaxHost = 40;

struct Record {
  std::string name; /* dotted, no trailing dot */
  uint16_t type = 0;
  bool flush = false; /* cache-flush bit: a record only we may answer */
  uint32_t ttl = 0;
  uint32_t ip = 0;              /* A, host order (192.168.0.104 = 0xC0A80068) */
  std::string target;           /* PTR, SRV */
  uint16_t port = 0;            /* SRV */
  std::vector<std::string> txt; /* TXT "key=value" strings */
};

struct Question {
  std::string name;
  uint16_t type = 0;
  bool unicast = false; /* QU bit */
};

struct Message {
  uint16_t id = 0;
  bool response = false;
  std::vector<Question> questions;
  std::vector<Record> answers, authority, additional;
};

/* False for anything malformed (truncated, bad pointers, name loops). Records
   of other types keep only name/type/ttl; other classes are dropped. */
bool parse(const uint8_t *data, size_t size, Message &out);
/* The packet, names compressed. */
std::string build(const Message &msg);

bool same_name(const std::string &a, const std::string &b); /* ASCII case-insensitive */
std::string txt_value(const std::vector<std::string> &txt, const char *key);

/* 1-40 of [A-Za-z0-9-], no hyphen first or last. */
bool valid_host(const std::string &host);
/* The setting lower-cased when valid, else "ps5-" + slug of the console name
   (a name already starting with "ps5-" keeps its own), else "ps5-" + the first
   4 characters of @id. */
std::string pick_host(const std::string &setting, const std::string &console_name,
                      const std::string &id);
/* After a conflict: "a" -> "a-2", "a-2" -> "a-3" (stays within 40). */
std::string next_host(const std::string &host);

/* What this console announces; the service instance is named like the host. */
struct Self {
  std::string host; /* without ".local" */
  uint32_t ip = 0;
  uint16_t port = 0;
  std::vector<std::string> txt;
};
/* A, SRV, TXT, PTR _aniketos._tcp, PTR _services._dns-sd._udp, in that order. */
std::vector<Record> own_records(const Self &self, uint32_t ttl = kTtl);

/* Indexes into own_records for a query. Known answers with at least half our
   TTL left are left out; additional = what a resolver needs next. */
struct Answer {
  std::vector<size_t> answers, additional;
  bool unicast = false; /* every question we answer asked for a unicast reply */
};
Answer answer(const Message &query, const std::vector<Record> &own);
/* The response for @a; @legacy (a querier not on port 5353): echo id and
   questions, TTL at most 10, no cache-flush bits. */
Message make_reply(const Message &query, const std::vector<Record> &own, const Answer &a,
                   bool legacy);
/* Another device claims our host or instance name with other data: in its
   answers, or (while we probe) in its own probe when its data sorts later. */
bool conflicts(const Message &msg, const std::vector<Record> &own, bool probing);

/* Probe for our names (ANY, multicast answers) with our records in authority. */
Message probe(const std::vector<Record> &own);
/* Browse query: PTR _aniketos._tcp.local. */
Message browse();

struct Peer {
  std::string instance, host, id, name, model, fw, ver;
  uint32_t ip = 0;
  uint16_t port = 0;
  bool pin = false;
  uint32_t ttl = 0; /* 0 = goodbye: forget it */
};
/* Every _aniketos._tcp instance a response describes (SRV + TXT with an id
   + the A of its target). */
std::vector<Peer> peers_in(const Message &msg);

} // namespace web::mdns

namespace web {
/* The responder (connect/api/consoles.cpp), driven by connect_server_apply:
   runs while the server does; a new port or name setting restarts it. */
void mdns_apply(bool enabled, int port, const std::string &host_setting);
/* The announced name without ".local"; "" while off, probing or unavailable. */
std::string mdns_host();
} // namespace web
