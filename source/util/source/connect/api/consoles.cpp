/* /api/v1/consoles and the mDNS responder behind it: while the Connect
   server runs, the console answers for <host>.local and _aniketos._tcp.local
   (RFC 6762/6763) and lists the other consoles that do the same. One thread,
   one UDP socket on 5353 shared with the system's own responder
   (SO_REUSEPORT); it sleeps in poll() and answers each record at most once a
   second. Packets and rules: connect/mdns.cpp. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/mdns.hpp"

#include <onion/log.h>
#include <onion/version.h>

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

extern "C" {
#include <sha256.h>
int sceSystemServiceParamGetString(int param_id, char *buf, size_t size);
int sceKernelGetHwModelName(char *name);
int sceKernelGetHwSerialNumber(char *serial);
}

/* After the C++ headers: it pulls stdatomic.h (see cpp_service.cpp). */
#include "common_utils.h"
#include "util_platform.h"
#include <onion/net.h>

namespace web {
namespace {

namespace md = web::mdns;

constexpr uint16_t kPort = 5353;
constexpr const char *kGroup = "224.0.0.251";
constexpr int kSystemNameParam = 6; /* SCE_SYSTEM_SERVICE_PARAM_ID_SYSTEM_NAME */
constexpr uint64_t kBrowseMs = 60000;
constexpr uint64_t kIpCheckMs = 5000;
constexpr int kUnicastPerSecond = 20;

uint64_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000 + static_cast<uint64_t>(ts.tv_nsec) / 1000000;
}

uint32_t current_ip() {
  char text[64] = "";
  in_addr a{};
  if (get_ip_address(text, sizeof(text)) < 0 || inet_pton(AF_INET, text, &a) != 1)
    return 0;
  return ntohl(a.s_addr);
}

std::string ip_text(uint32_t ip) {
  char out[INET_ADDRSTRLEN] = "";
  in_addr a{};
  a.s_addr = htonl(ip);
  inet_ntop(AF_INET, &a, out, sizeof(out));
  return out;
}

struct Entry {
  md::Peer peer;
  time_t last_seen = 0;
  uint64_t expires = 0; /* now_ms deadline */
};

struct Responder {
  std::mutex lock; // guards the fields below (the thread handle only in apply)
  pthread_t thread{};
  bool started = false;
  int port = 0;
  std::string setting;
  std::string host;          /* announced name; "" until announced */
  const char *state = "off"; /* off|probing|running|unavailable */
  std::map<std::string, Entry> peers; /* by id */
  std::string id, name, model, fw;    /* this console, read once */
  std::atomic<bool> stop{false};
  std::atomic<bool> browse_now{false};
} responder;

/* Stable and not the serial: a salted hash of it (the MAC without one). */
std::string console_id() {
  char serial[128] = {};
  std::string source;
  if (sceKernelGetHwSerialNumber(serial) == 0 && serial[0])
    source = serial;
  else if (char mac[32] = {}; onion_net_get_mac_address(mac, sizeof(mac)))
    source = mac;
  const std::string salted = "AniketosHEN console id:" + source;
  SHA256_CTX ctx;
  uint8_t digest[SHA256_BLOCK_SIZE];
  sha256_init(&ctx);
  sha256_update(&ctx, reinterpret_cast<const uint8_t *>(salted.data()), salted.size());
  sha256_final(&ctx, digest);
  char out[13];
  for (int i = 0; i < 6; ++i)
    std::snprintf(out + i * 2, 3, "%02x", digest[i]);
  return out;
}

void read_identity() {
  std::lock_guard<std::mutex> g(responder.lock);
  if (!responder.id.empty())
    return;
  responder.id = console_id();
  char name[128] = {};
  if (sceSystemServiceParamGetString(kSystemNameParam, name, sizeof(name) - 1) == 0)
    responder.name = name;
  char model[128] = {};
  if (sceKernelGetHwModelName(model) == 0)
    responder.model = model;
  const uint32_t major = util_system_fw_major(); /* 0x1140 -> "11.40" */
  char fw[16] = "";
  if (major)
    std::snprintf(fw, sizeof(fw), "%x.%02x", (major >> 8) & 0xff, major & 0xff);
  responder.fw = fw;
  LOG_INFO("[mdns] console id %s, name %s, model '%s'", responder.id.c_str(),
           responder.name.empty() ? "unknown" : "read", responder.model.c_str());
}

cJSON *console_json(const md::Peer &p, time_t last_seen) {
  cJSON *o = cJSON_CreateObject();
  const std::string ip = ip_text(p.ip);
  const std::string url = "http://" + (p.host.empty() ? ip : p.host + ".local") + ":" +
                          std::to_string(p.port) + "/";
  cJSON_AddStringToObject(o, "id", p.id.c_str());
  cJSON_AddStringToObject(o, "host", p.host.c_str());
  cJSON_AddStringToObject(o, "url", url.c_str());
  cJSON_AddStringToObject(o, "ip", ip.c_str());
  cJSON_AddNumberToObject(o, "port", p.port);
  cJSON_AddStringToObject(o, "name", p.name.c_str());
  cJSON_AddStringToObject(o, "model", p.model.c_str());
  cJSON_AddStringToObject(o, "fw", p.fw.c_str());
  cJSON_AddStringToObject(o, "ver", p.ver.c_str());
  cJSON_AddBoolToObject(o, "pin", p.pin);
  cJSON_AddNumberToObject(o, "last_seen", static_cast<double>(last_seen));
  return o;
}

/* Caller holds responder.lock. */
md::Peer self_peer(uint32_t ip) {
  md::Peer p;
  p.id = responder.id;
  p.host = responder.host;
  p.name = responder.name;
  p.model = responder.model;
  p.fw = responder.fw;
  p.ver = ONIONHEN_VERSION;
  p.pin = pin_set();
  p.ip = ip;
  p.port = static_cast<uint16_t>(responder.port);
  return p;
}

cJSON *consoles_json() {
  const uint32_t ip = current_ip();
  std::lock_guard<std::mutex> g(responder.lock);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "self", console_json(self_peer(ip), time(nullptr)));
  std::vector<const Entry *> list;
  for (const auto &kv : responder.peers)
    list.push_back(&kv.second);
  std::sort(list.begin(), list.end(), [](const Entry *a, const Entry *b) {
    return a->peer.name != b->peer.name ? a->peer.name < b->peer.name : a->peer.id < b->peer.id;
  });
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const Entry *e : list)
    cJSON_AddItemToArray(items, console_json(e->peer, e->last_seen));
  cJSON_AddStringToObject(data, "mdns", responder.state);
  return data;
}

void publish_change() { sse_broadcast("consoles", onion_cjson::print_owned(consoles_json())); }

void set_state(const char *state, const std::string &host) {
  {
    std::lock_guard<std::mutex> g(responder.lock);
    if (responder.state == state && responder.host == host)
      return;
    responder.state = state;
    responder.host = host;
  }
  publish_change();
}

int open_socket(uint32_t ip) {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0)
    return -errno;
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(kPort);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  ip_mreq mreq{};
  inet_pton(AF_INET, kGroup, &mreq.imr_multiaddr);
  mreq.imr_interface.s_addr = htonl(ip);
  in_addr iface = mreq.imr_interface;
  unsigned char ttl = 255, loop = 0; /* RFC 6762 §11: TTL 255 */
  if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
      setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) != 0) {
    const int err = errno;
    close(fd);
    return -err;
  }
  setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &iface, sizeof(iface));
  setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
  setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  return fd;
}

void send_to(int fd, const md::Message &msg, const sockaddr_in *to) {
  sockaddr_in group{};
  if (!to) {
    group.sin_family = AF_INET;
    group.sin_port = htons(kPort);
    inet_pton(AF_INET, kGroup, &group.sin_addr);
    to = &group;
  }
  const std::string pkt = md::build(msg);
  sendto(fd, pkt.data(), pkt.size(), 0, reinterpret_cast<const sockaddr *>(to), sizeof(*to));
}

/* One run of the responder on one address; returns when stopped or when
   the address changed (then the caller starts again). */
class Run {
public:
  Run(int fd, uint32_t ip, std::string host) : fd_(fd), ip_(ip), host_(std::move(host)) {}

  void loop() {
    restart(now_ms() % 250); /* RFC 6762 §8.1: random 0-250 ms first */
    uint64_t ip_check = now_ms() + kIpCheckMs;
    while (!responder.stop.load()) {
      const uint64_t now = now_ms();
      const int wait = next_ > now ? static_cast<int>(std::min<uint64_t>(next_ - now, 500)) : 0;
      pollfd p{fd_, POLLIN, 0};
      if (poll(&p, 1, wait) > 0 && (p.revents & POLLIN))
        receive();
      if (responder.stop.load())
        break;
      const uint64_t t = now_ms();
      if (t >= next_)
        step(t);
      if (phase_ == Phase::Running && responder.browse_now.exchange(false))
        send_to(fd_, md::browse(), nullptr);
      expire(t);
      if (t >= ip_check) {
        ip_check = t + kIpCheckMs;
        if (current_ip() != ip_)
          break;
        if (txt() != self_.txt) /* PIN switched: announce the new TXT */
          announce_again(t);
      }
    }
    if (phase_ != Phase::Probing) /* goodbye: TTL 0 */
      send_to(fd_, unsolicited(md::own_records(self_, 0)), nullptr);
  }

private:
  enum class Phase { Probing, Announcing, Running };

  std::vector<std::string> txt() {
    std::lock_guard<std::mutex> g(responder.lock);
    std::string name = responder.name.substr(0, 180);
    return {"id=" + responder.id, "name=" + name, "model=" + responder.model,
            "fw=" + responder.fw, std::string("ver=") + ONIONHEN_VERSION,
            pin_set() ? "pin=1" : "pin=0"};
  }

  void restart(uint64_t delay) {
    self_ = {host_, ip_, static_cast<uint16_t>(port()), txt()};
    own_ = md::own_records(self_);
    phase_ = Phase::Probing;
    sent_ = 0;
    next_ = now_ms() + delay;
    set_state("probing", "");
  }

  void announce_again(uint64_t now) {
    self_.txt = txt();
    own_ = md::own_records(self_);
    phase_ = Phase::Announcing;
    sent_ = 0;
    next_ = now;
    publish_change();
  }

  static int port() {
    std::lock_guard<std::mutex> g(responder.lock);
    return responder.port;
  }

  static md::Message unsolicited(std::vector<md::Record> records) {
    md::Message m;
    m.response = true;
    m.answers = std::move(records);
    return m;
  }

  void step(uint64_t now) {
    switch (phase_) {
    case Phase::Probing:
      if (sent_ < 3) {
        send_to(fd_, md::probe(own_), nullptr);
        ++sent_;
        next_ = now + 250;
      } else {
        phase_ = Phase::Announcing;
        sent_ = 0;
        next_ = now;
      }
      break;
    case Phase::Announcing:
      send_to(fd_, unsolicited(own_), nullptr);
      for (uint64_t &t : last_multicast_)
        t = now;
      if (++sent_ == 1) {
        set_state("running", host_);
        LOG_INFO("[mdns] %s.local announced", host_.c_str());
        send_to(fd_, md::browse(), nullptr);
      }
      next_ = now + 1000;
      if (sent_ == 2) {
        phase_ = Phase::Running;
        next_ = now + kBrowseMs;
      }
      break;
    case Phase::Running:
      send_to(fd_, md::browse(), nullptr);
      next_ = now + kBrowseMs;
      break;
    }
  }

  void conflict(uint64_t now) {
    const std::string old = host_;
    host_ = md::next_host(host_);
    LOG_WARN("[mdns] %s.local is taken on the network; trying %s.local", old.c_str(),
             host_.c_str());
    /* RFC 6762 §8.1: after 15 conflicts in 10 s, wait 5 s between tries */
    if (now - conflict_window_ > 10000) {
      conflict_window_ = now;
      conflicts_ = 0;
    }
    restart(++conflicts_ >= 15 ? 5000 : 0);
  }

  void receive() {
    for (int i = 0; i < 32; ++i) { /* a burst at most per wake */
      sockaddr_in from{};
      socklen_t len = sizeof(from);
      const ssize_t n = recvfrom(fd_, buf_.data(), buf_.size(), 0,
                                 reinterpret_cast<sockaddr *>(&from), &len);
      if (n <= 0)
        return;
      if (ntohl(from.sin_addr.s_addr) == ip_ && ntohs(from.sin_port) == kPort)
        continue; /* the system's responder or our own echo */
      md::Message msg;
      if (!md::parse(buf_.data(), static_cast<size_t>(n), msg))
        continue;
      const uint64_t now = now_ms();
      if (md::conflicts(msg, own_, phase_ == Phase::Probing)) {
        conflict(now);
        return;
      }
      if (msg.response)
        learn(msg, now);
      else if (phase_ != Phase::Probing)
        reply(msg, from, now);
    }
  }

  void reply(const md::Message &query, const sockaddr_in &from, uint64_t now) {
    md::Answer a = md::answer(query, own_);
    if (a.answers.empty())
      return;
    const bool legacy = ntohs(from.sin_port) != kPort;
    if (legacy || a.unicast) {
      if (now - unicast_window_ >= 1000) {
        unicast_window_ = now;
        unicast_count_ = 0;
      }
      if (++unicast_count_ > kUnicastPerSecond)
        return;
      send_to(fd_, md::make_reply(query, own_, a, legacy), &from);
      return;
    }
    /* RFC 6762 §6: a record goes to the group at most once a second */
    const auto recent = [&](size_t i) { return now - last_multicast_[i] < 1000; };
    std::erase_if(a.answers, recent);
    std::erase_if(a.additional, recent);
    if (a.answers.empty())
      return;
    for (size_t i : a.answers)
      last_multicast_[i] = now;
    for (size_t i : a.additional)
      last_multicast_[i] = now;
    send_to(fd_, md::make_reply(query, own_, a, false), nullptr);
  }

  void learn(const md::Message &msg, uint64_t now) {
    bool changed = false;
    {
      std::lock_guard<std::mutex> g(responder.lock);
      for (md::Peer &p : md::peers_in(msg)) {
        if (!p.id.empty() && p.id == responder.id)
          continue;
        if (p.ttl == 0) {
          changed |= std::erase_if(responder.peers, [&](const auto &kv) {
                       return md::same_name(kv.second.peer.instance, p.instance);
                     }) > 0;
          continue;
        }
        if (responder.peers.size() >= 32 && !responder.peers.count(p.id))
          continue;
        Entry &e = responder.peers[p.id];
        const md::Peer &o = e.peer;
        changed |= o.host != p.host || o.ip != p.ip || o.port != p.port || o.name != p.name ||
                   o.model != p.model || o.fw != p.fw || o.ver != p.ver || o.pin != p.pin;
        e.expires = now + static_cast<uint64_t>(std::min<uint32_t>(p.ttl, 4500)) * 1000;
        e.last_seen = time(nullptr);
        e.peer = std::move(p);
      }
    }
    if (changed)
      publish_change();
  }

  void expire(uint64_t now) {
    bool changed;
    {
      std::lock_guard<std::mutex> g(responder.lock);
      changed = std::erase_if(responder.peers,
                              [&](const auto &kv) { return kv.second.expires <= now; }) > 0;
    }
    if (changed)
      publish_change();
  }

  int fd_;
  std::vector<uint8_t> buf_ = std::vector<uint8_t>(9000); /* off the thread stack */
  uint32_t ip_;
  std::string host_;
  md::Self self_;
  std::vector<md::Record> own_;
  Phase phase_ = Phase::Probing;
  int sent_ = 0;
  uint64_t next_ = 0;
  uint64_t last_multicast_[5] = {};
  uint64_t unicast_window_ = 0, conflict_window_ = 0;
  int unicast_count_ = 0, conflicts_ = 0;
};

/* Sleeps up to @ms in short steps; false when asked to stop. */
bool nap(int ms) {
  for (; ms > 0 && !responder.stop.load(); ms -= 250)
    usleep(250 * 1000);
  return !responder.stop.load();
}

void *responder_thread(void *) {
  read_identity();
  std::string host;
  {
    std::lock_guard<std::mutex> g(responder.lock);
    host = md::pick_host(responder.setting, responder.name, responder.id);
    if (!responder.setting.empty() && !md::valid_host(responder.setting))
      LOG_WARN("[mdns] network name '%s' is not valid; using %s",
               responder.setting.c_str(), host.c_str());
  }
  while (!responder.stop.load()) {
    const uint32_t ip = current_ip();
    if (!ip) { /* no network yet */
      set_state("probing", "");
      nap(2000);
      continue;
    }
    const int fd = open_socket(ip);
    if (fd == -EADDRINUSE) { /* the system's responder keeps 5353 to itself */
      LOG_WARN("[mdns] UDP 5353 is in use; .local name off");
      set_state("unavailable", "");
      return nullptr;
    }
    if (fd < 0) { /* the network is still coming up */
      LOG_WARN("[mdns] UDP 5353: errno %d; trying again in 10 s", -fd);
      nap(10000);
      continue;
    }
    Run(fd, ip, host).loop();
    close(fd);
  }
  return nullptr;
}

void get_consoles(Request &req, Response &res) {
  if (req.query.count("refresh") && req.query["refresh"] == "1")
    responder.browse_now = true;
  ok(res, consoles_json());
}

} // namespace

void mdns_apply(bool enabled, int port, const std::string &setting) {
  if (responder.started) {
    {
      std::lock_guard<std::mutex> g(responder.lock);
      if (enabled && responder.port == port && responder.setting == setting)
        return;
    }
    responder.stop = true;
    pthread_join(responder.thread, nullptr); /* wakes within 500 ms */
    responder.started = false;
    std::lock_guard<std::mutex> g(responder.lock);
    responder.state = "off";
    responder.host.clear();
    responder.peers.clear();
  }
  if (!enabled)
    return;
  {
    std::lock_guard<std::mutex> g(responder.lock);
    responder.port = port;
    responder.setting = setting;
  }
  responder.stop = false;
  responder.started = pthread_create(&responder.thread, nullptr, responder_thread, nullptr) == 0;
}

std::string mdns_host() {
  std::lock_guard<std::mutex> g(responder.lock);
  return responder.host;
}

namespace api {
void register_consoles() { route(Method::Get, "/api/v1/consoles", Authed, get_consoles); }
} // namespace api

} // namespace web
