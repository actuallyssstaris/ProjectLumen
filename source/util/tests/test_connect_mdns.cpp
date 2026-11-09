/* Host tests for the mDNS packets and rules (connect/mdns.hpp). */
#include "test_harness.h"

#include "connect/mdns.hpp"

#include <string>
#include <vector>

namespace {

namespace md = web::mdns;

md::Self alex() {
  return {"ps5-alex", 0xC0A80068, 5055,
          {"id=3fa2c91b0d7e", "name=Alex PS5", "model=CFI-2016", "fw=11.40", "ver=0.04t",
           "pin=1"}};
}

bool reparse(const md::Message &in, md::Message &out) {
  const std::string pkt = md::build(in);
  return md::parse(reinterpret_cast<const uint8_t *>(pkt.data()), pkt.size(), out);
}

md::Message query(const char *name, uint16_t type, bool unicast = false) {
  md::Message q;
  q.questions.push_back({name, type, unicast});
  return q;
}

int test_round_trip() {
  const std::vector<md::Record> own = md::own_records(alex());
  md::Message m;
  m.response = true;
  m.answers = own;
  const std::string pkt = md::build(m);
  /* "local" written twice (A name, SRV target), else pointers */
  size_t locals = 0;
  for (size_t at = pkt.find("\x05local"); at != std::string::npos; at = pkt.find("\x05local", at + 1))
    ++locals;
  TEST_ASSERT_EQ_INT(2, static_cast<int>(locals));
  md::Message back;
  TEST_ASSERT_TRUE(reparse(m, back));
  TEST_ASSERT_TRUE(back.response);
  TEST_ASSERT_EQ_INT(5, static_cast<int>(back.answers.size()));
  TEST_ASSERT_STREQ("ps5-alex.local", back.answers[0].name.c_str());
  TEST_ASSERT_TRUE(back.answers[0].ip == 0xC0A80068 && back.answers[0].flush);
  TEST_ASSERT_STREQ("ps5-alex._aniketos._tcp.local", back.answers[1].name.c_str());
  TEST_ASSERT_EQ_INT(5055, back.answers[1].port);
  TEST_ASSERT_STREQ("ps5-alex.local", back.answers[1].target.c_str());
  TEST_ASSERT_EQ_INT(6, static_cast<int>(back.answers[2].txt.size()));
  TEST_ASSERT_TRUE(md::txt_value(back.answers[2].txt, "name") == "Alex PS5");
  TEST_ASSERT_STREQ("_aniketos._tcp.local", back.answers[3].name.c_str());
  TEST_ASSERT_TRUE(!back.answers[3].flush && back.answers[3].ttl == md::kTtl);
  TEST_ASSERT_STREQ("ps5-alex._aniketos._tcp.local", back.answers[3].target.c_str());
  TEST_ASSERT_STREQ("_aniketos._tcp.local", back.answers[4].target.c_str());
  return 0;
}

int test_bad_packets() {
  md::Message m;
  const uint8_t short_header[] = {0, 0, 0, 0, 0, 1};
  TEST_ASSERT_TRUE(!md::parse(short_header, sizeof(short_header), m));
  /* one question whose name points at itself */
  const uint8_t loop[] = {0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0xC0, 12, 0, 1, 0, 1};
  TEST_ASSERT_TRUE(!md::parse(loop, sizeof(loop), m));
  /* a pointer forwards */
  const uint8_t fwd[] = {0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0xC0, 14, 0, 1, 0, 1, 0};
  TEST_ASSERT_TRUE(!md::parse(fwd, sizeof(fwd), m));
  /* a label longer than the packet */
  const uint8_t label[] = {0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 40, 'a', 'b'};
  TEST_ASSERT_TRUE(!md::parse(label, sizeof(label), m));
  /* an A record whose rdata length runs past the end */
  const uint8_t rdata[] = {0, 0, 0x84, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 'a', 0,
                           0, 1, 0, 1, 0, 0, 0, 120, 0, 9, 1, 2, 3, 4};
  TEST_ASSERT_TRUE(!md::parse(rdata, sizeof(rdata), m));
  /* a TXT string longer than its rdata */
  const uint8_t txt[] = {0, 0, 0x84, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 'a', 0,
                         0, 16, 0, 1, 0, 0, 0, 120, 0, 2, 5, 'x'};
  TEST_ASSERT_TRUE(!md::parse(txt, sizeof(txt), m));
  /* an opcode other than a standard query */
  const uint8_t opcode[] = {0, 0, 0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  TEST_ASSERT_TRUE(!md::parse(opcode, sizeof(opcode), m));
  /* a real QU query for ps5-alex.local A, class IN with the top bit */
  const uint8_t qu[] = {0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 8, 'p', 's', '5', '-', 'a', 'l',
                        'e', 'x', 5, 'l', 'o', 'c', 'a', 'l', 0, 0, 1, 0x80, 1};
  TEST_ASSERT_TRUE(md::parse(qu, sizeof(qu), m));
  TEST_ASSERT_TRUE(!m.response && m.questions.size() == 1 && m.questions[0].unicast);
  TEST_ASSERT_STREQ("ps5-alex.local", m.questions[0].name.c_str());
  return 0;
}

int test_answers() {
  const std::vector<md::Record> own = md::own_records(alex());
  md::Answer a = md::answer(query("PS5-ALEX.local", md::kTypeA), own);
  TEST_ASSERT_TRUE(a.answers == std::vector<size_t>{0} && a.additional.empty() && !a.unicast);
  a = md::answer(query("ps5-alex.local", md::kTypeA, true), own);
  TEST_ASSERT_TRUE(a.unicast);
  a = md::answer(query("_aniketos._tcp.local", md::kTypePtr), own);
  TEST_ASSERT_TRUE(a.answers == std::vector<size_t>{3});
  TEST_ASSERT_TRUE((a.additional == std::vector<size_t>{1, 2, 0}));
  a = md::answer(query("ps5-alex._aniketos._tcp.local", md::kTypeAny), own);
  TEST_ASSERT_TRUE((a.answers == std::vector<size_t>{1, 2}) &&
                   a.additional == std::vector<size_t>{0});
  a = md::answer(query("_services._dns-sd._udp.local", md::kTypePtr), own);
  TEST_ASSERT_TRUE(a.answers == std::vector<size_t>{4});
  TEST_ASSERT_TRUE(md::answer(query("other.local", md::kTypeA), own).answers.empty());
  TEST_ASSERT_TRUE(md::answer(query("ps5-alex.local", 28 /* AAAA */), own).answers.empty());
  /* known answer with enough TTL left: suppressed; with too little: answered */
  md::Message known = query("_aniketos._tcp.local", md::kTypePtr);
  known.answers.push_back(own[3]);
  known.answers.back().ttl = md::kTtl / 2;
  TEST_ASSERT_TRUE(md::answer(known, own).answers.empty());
  known.answers.back().ttl = md::kTtl / 2 - 1;
  TEST_ASSERT_TRUE(md::answer(known, own).answers.size() == 1);
  md::Message resp = query("ps5-alex.local", md::kTypeA);
  resp.response = true;
  TEST_ASSERT_TRUE(md::answer(resp, own).answers.empty());

  /* legacy unicast: id + questions echoed, TTL <= 10, no flush bit */
  md::Message q = query("ps5-alex.local", md::kTypeA);
  q.id = 0x1234;
  const md::Message r = md::make_reply(q, own, md::answer(q, own), true);
  md::Message back;
  TEST_ASSERT_TRUE(reparse(r, back));
  TEST_ASSERT_TRUE(back.response && back.id == 0x1234 && back.questions.size() == 1);
  TEST_ASSERT_TRUE(back.answers.size() == 1 && back.answers[0].ttl == 10 &&
                   !back.answers[0].flush);
  const md::Message mc = md::make_reply(q, own, md::answer(q, own), false);
  TEST_ASSERT_TRUE(mc.id == 0 && mc.questions.empty() && mc.answers[0].flush);
  return 0;
}

int test_conflicts() {
  const std::vector<md::Record> own = md::own_records(alex());
  md::Self other = alex();
  other.ip = 0xC0A80069;
  md::Message resp;
  resp.response = true;
  resp.answers = md::own_records(other);
  TEST_ASSERT_TRUE(md::conflicts(resp, own, false));
  resp.answers = md::own_records(alex()); /* same data: e.g. the system's own name */
  TEST_ASSERT_TRUE(!md::conflicts(resp, own, false));
  md::Self elsewhere = other;
  elsewhere.host = "ps5-bob";
  resp.answers = md::own_records(elsewhere);
  TEST_ASSERT_TRUE(!md::conflicts(resp, own, false));
  /* simultaneous probes: the higher address wins */
  md::Message theirs = md::probe(md::own_records(other));
  TEST_ASSERT_TRUE(md::conflicts(theirs, own, true));
  TEST_ASSERT_TRUE(!md::conflicts(theirs, own, false));
  other.ip = 0xC0A80067;
  theirs = md::probe(md::own_records(other));
  TEST_ASSERT_TRUE(!md::conflicts(theirs, own, true));
  /* our probe is well formed: QM ANY questions + authority */
  md::Message p;
  TEST_ASSERT_TRUE(reparse(md::probe(own), p));
  TEST_ASSERT_TRUE(p.questions.size() == 2 && !p.questions[0].unicast &&
                   p.questions[0].type == md::kTypeAny && p.authority.size() == 3);
  return 0;
}

int test_names() {
  TEST_ASSERT_TRUE(md::valid_host("ps5-alex"));
  TEST_ASSERT_TRUE(md::valid_host("A"));
  TEST_ASSERT_TRUE(!md::valid_host(""));
  TEST_ASSERT_TRUE(!md::valid_host("-a"));
  TEST_ASSERT_TRUE(!md::valid_host("a-"));
  TEST_ASSERT_TRUE(!md::valid_host("a.b"));
  TEST_ASSERT_TRUE(!md::valid_host("a b"));
  TEST_ASSERT_TRUE(!md::valid_host(std::string(41, 'a')));
  TEST_ASSERT_TRUE(md::valid_host(std::string(40, 'a')));
  TEST_ASSERT_TRUE(md::pick_host("Living-Room", "x", "abcd") == "living-room");
  TEST_ASSERT_TRUE(md::pick_host("", "Alex's PS5", "abcd") == "ps5-alexs-ps5");
  TEST_ASSERT_TRUE(md::pick_host("", "PS5-7D7F88", "abcd") == "ps5-7d7f88");
  TEST_ASSERT_TRUE(md::pick_host("", "", "3fa2c91b") == "ps5-3fa2");
  TEST_ASSERT_TRUE(md::pick_host("", "\xc5\xbb\xc3\xb3\xc5\x82\xc4\x87", "3FA2") == "ps5-3fa2");
  TEST_ASSERT_TRUE(md::pick_host("bad name", "", "3fa2") == "ps5-3fa2");
  const std::string longname = md::pick_host("", std::string(60, 'x'), "abcd");
  TEST_ASSERT_TRUE(longname.size() == 40 && md::valid_host(longname));
  TEST_ASSERT_TRUE(md::next_host("ps5-alex") == "ps5-alex-2");
  TEST_ASSERT_TRUE(md::next_host("ps5-alex-2") == "ps5-alex-3");
  TEST_ASSERT_TRUE(md::next_host("ps5-7d7f88") == "ps5-7d7f88-2");
  TEST_ASSERT_TRUE(md::next_host("ps5-2020") == "ps5-2020-2");
  const std::string capped = md::next_host(std::string(40, 'a'));
  TEST_ASSERT_TRUE(capped.size() == 40 && md::valid_host(capped));
  return 0;
}

int test_peers() {
  md::Self bob = alex();
  bob.host = "ps5-bob";
  bob.ip = 0xC0A80069;
  bob.txt[0] = "id=000000000b0b";
  md::Message resp;
  resp.response = true;
  const std::vector<md::Record> recs = md::own_records(bob);
  resp.answers = {recs[3]};
  resp.additional = {recs[1], recs[2], recs[0]};
  md::Message back;
  TEST_ASSERT_TRUE(reparse(resp, back));
  std::vector<md::Peer> peers = md::peers_in(back);
  TEST_ASSERT_EQ_INT(1, static_cast<int>(peers.size()));
  TEST_ASSERT_STREQ("000000000b0b", peers[0].id.c_str());
  TEST_ASSERT_STREQ("ps5-bob", peers[0].host.c_str());
  TEST_ASSERT_STREQ("ps5-bob", peers[0].instance.c_str());
  TEST_ASSERT_TRUE(peers[0].ip == 0xC0A80069 && peers[0].port == 5055 && peers[0].pin);
  TEST_ASSERT_STREQ("CFI-2016", peers[0].model.c_str());
  TEST_ASSERT_TRUE(peers[0].ttl == md::kTtl);
  /* without the A record it is not usable yet */
  resp.additional.pop_back();
  TEST_ASSERT_TRUE(md::peers_in(resp).empty());
  /* goodbye */
  resp.answers = md::own_records(bob, 0);
  resp.additional.clear();
  peers = md::peers_in(resp);
  TEST_ASSERT_TRUE(peers.size() == 1 && peers[0].ttl == 0 && peers[0].instance == "ps5-bob");
  resp.answers = {md::own_records(bob, 0)[3]}; /* PTR goodbye alone */
  peers = md::peers_in(resp);
  TEST_ASSERT_TRUE(peers.size() == 1 && peers[0].ttl == 0 && peers[0].instance == "ps5-bob");
  /* queries describe no peers */
  TEST_ASSERT_TRUE(md::peers_in(md::browse()).empty());
  return 0;
}

} // namespace

extern "C" int test_connect_mdns_suite(void) {
  int failures = 0;
  failures += onion_test_run("connect_mdns.round_trip", test_round_trip);
  failures += onion_test_run("connect_mdns.bad_packets", test_bad_packets);
  failures += onion_test_run("connect_mdns.answers", test_answers);
  failures += onion_test_run("connect_mdns.conflicts", test_conflicts);
  failures += onion_test_run("connect_mdns.names", test_names);
  failures += onion_test_run("connect_mdns.peers", test_peers);
  return failures;
}
