/* x5Guard built-in DNS: the server thread (x5guard_dns_service.hpp).

   Ported from nanoDNS 0.4 (https://github.com/drakmor/nanoDNS),
   (c) Drakmor, GPL-3.0: one thread that answers or passes on one request at
   a time. Changed for AniketosHEN: it lives in the util daemon and follows
   a Toolbox switch, a taken port is reported and retried instead of ending
   the server, the upstream socket exists only while a request is passed on,
   the time budget is shared between the upstream servers, and the server
   that answered last is asked first.

   This program is free software; you can redistribute it and/or modify it
   under the terms of the GNU General Public License as published by the
   Free Software Foundation; either version 3, or (at your option) any
   later version. */
#include "x5guard_dns_service.hpp"

#include "x5guard_dns.hpp"

#include <onion/fs.h>
#include <onion/log.h>
#include <onion/notify.h>
#include <onion/proc_query.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>

namespace {

using namespace onion::x5guard_dns;

constexpr long kLogCap = 256 * 1024;      /* the log starts over past this */
constexpr size_t kConfigCap = 256 * 1024; /* a bigger rules file is not read */
constexpr int kPollMs = 250;              /* how soon a stop is seen */
constexpr int kIpv6RetryMs = 60000;
constexpr int kStatusEveryMs = 30000; /* the counters in the status file */
constexpr const char *kOtherServer = "nanodns.elf";

enum class State { Off, Starting, Running, Busy, Failed };
constexpr const char *kStateNames[] = {"off", "starting", "running", "busy", "failed"};

struct Server {
  std::mutex apply_lock; /* one x5guard_dns_apply at a time; guards the next two */
  pthread_t thread{};
  bool started = false;
  std::atomic<bool> stop{false};
  Service service; /* fixed while the thread runs */

  std::mutex lock; /* the status below */
  State state = State::Off;
  int error = 0;
  std::string bind, holder;
  size_t rules = 0, exceptions = 0;
  std::atomic<uint32_t> requests{0}, blocked{0}, forwarded{0}, failed{0}, refused{0};
} server;

int64_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return int64_t(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

void write_status() {
  const std::string json = x5guard_dns_status_json();
  write_file_atomic_if_changed(server.service.status_path.c_str(), json.data(),
                               json.size());
}

void set_state(State state, int error = 0, const std::string &holder = {}) {
  {
    std::lock_guard<std::mutex> g(server.lock);
    server.state = state;
    server.error = error;
    server.holder = holder;
  }
  write_status();
}

bool read_text(const std::string &path, std::string *out) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;
  out->resize(kConfigCap + 1);
  const size_t got = std::fread(out->data(), 1, out->size(), file);
  std::fclose(file);
  if (got > kConfigCap)
    return false;
  out->resize(got);
  return true;
}

/* The socket, or -errno. No SO_REUSEADDR: while another DNS server holds the
   port the bind must fail, whichever address either of them listens on. */
int open_listener(int family, const Config &config, uint16_t port) {
  const int fd = socket(family, SOCK_DGRAM, 0);
  if (fd < 0)
    return -errno;
  sockaddr_storage addr{};
  socklen_t size = 0;
  if (family == AF_INET6) {
    const int on = 1;
    setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on));
    auto *in6 = reinterpret_cast<sockaddr_in6 *>(&addr);
    in6->sin6_family = AF_INET6;
    in6->sin6_port = htons(port);
    std::memcpy(&in6->sin6_addr, config.bind6, 16);
    size = sizeof(*in6);
  } else {
    auto *in4 = reinterpret_cast<sockaddr_in *>(&addr);
    in4->sin_family = AF_INET;
    in4->sin_port = htons(port);
    in4->sin_addr.s_addr = config.bind4;
    size = sizeof(*in4);
  }
  if (bind(fd, reinterpret_cast<sockaddr *>(&addr), size) != 0) {
    const int err = errno;
    close(fd);
    return -err;
  }
  return fd;
}

std::string ip_text(int family, const void *addr) {
  char text[INET6_ADDRSTRLEN] = "?";
  inet_ntop(family, addr, text, sizeof(text));
  return text;
}

struct Listener {
  int family;
  int fd = -1;
  int64_t retry_at = 0;
};

/* Everything the server thread owns. */
struct Run {
  Config config;
  FILE *log = nullptr;
  Listener v4{AF_INET}, v6{AF_INET6};
  size_t first_upstream = 0;    /* the server that answered last */
  State told = State::Starting; /* the last state a toast was shown for */
  bool ipv6_warned = false;
  uint8_t query[kMaxPacket + 1]; /* one more: an oversized packet is seen */
  uint8_t reply[kMaxPacket + 1];

  __attribute__((format(printf, 2, 3))) void note(const char *fmt, ...) {
    if (!log)
      return;
    char when[32] = "?";
    const time_t now = time(nullptr);
    tm local{};
    if (localtime_r(&now, &local))
      strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &local);
    std::fprintf(log, "%s ", when);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(log, fmt, ap);
    va_end(ap);
    std::fputc('\n', log);
    std::fflush(log);
    if (std::ftell(log) > kLogCap) /* a record, not an archive */
      log = std::freopen(server.service.log_path.c_str(), "w", log);
  }

  void load_config() {
    const Service &service = server.service;
    std::string text;
    const char *source = "the rules file";
    if (!read_text(service.config_path, &text)) {
      struct stat st {};
      if (stat(service.config_path.c_str(), &st) == 0) {
        source = "the built-in rules (the file could not be read)";
        text = default_config_text();
      } else {
        if (read_text(service.import_path, &text)) {
          source = "the rules copied from nanoDNS";
        } else {
          source = "the default rules";
          text = default_config_text();
        }
        if (!write_file_atomic(service.config_path.c_str(), text.data(), text.size()))
          LOG_WARN("[X5GUARD:DNS] %s could not be written (errno %d)",
                   service.config_path.c_str(), errno);
      }
    }
    config = parse_config(text);
    for (const std::string &warning : config.warnings) {
      LOG_WARN("[X5GUARD:DNS] %s: %s", service.config_path.c_str(), warning.c_str());
      note("rules file %s", warning.c_str());
    }
    LOG_INFO("[X5GUARD:DNS] %s: %zu overrides, %zu exceptions, %zu upstream servers, "
             "%d ms",
             source, config.rules.size(), config.exceptions.size(),
             config.upstreams.size(), config.timeout_ms);
    note("started with %s: %zu overrides, %zu exceptions, %zu upstream servers", source,
         config.rules.size(), config.exceptions.size(), config.upstreams.size());
    std::lock_guard<std::mutex> g(server.lock);
    server.bind = ip_text(AF_INET, &config.bind4);
    server.rules = config.rules.size();
    server.exceptions = config.exceptions.size();
  }

  /* One toast per change of state, not one per retry. */
  void tell(State state, int error, const std::string &holder) {
    if (told == state)
      return;
    told = state;
    if (!server.service.notify)
      return;
    if (state == State::Running)
      onion_notify(true, "notify.x5guard.dns.started_fmt", server.bind.c_str());
    else if (state == State::Busy && !holder.empty())
      onion_notify(true, "notify.x5guard.dns.busy_fmt", holder.c_str());
    else if (state == State::Busy)
      onion_notify(true, "notify.x5guard.dns.busy");
    else if (state == State::Failed)
      onion_notify(true, "notify.x5guard.dns.failed_fmt", error);
  }

  void open_listeners(int64_t now) {
    const uint16_t port = server.service.port;
    if (v4.fd < 0 && now >= v4.retry_at) {
      const int fd = open_listener(AF_INET, config, port);
      if (fd >= 0) {
        v4.fd = fd;
        LOG_INFO("[X5GUARD:DNS] listening on %s:%u", server.bind.c_str(), port);
        note("listening on %s:%u", server.bind.c_str(), port);
        set_state(State::Running);
        tell(State::Running, 0, {});
      } else {
        v4.retry_at = now + server.service.port_retry_ms;
        const int err = -fd;
        const bool busy = err == EADDRINUSE;
        const std::string holder =
            busy && onion_find_pid(kOtherServer) > 0 ? kOtherServer : "";
        if (told != (busy ? State::Busy : State::Failed)) {
          LOG_WARN("[X5GUARD:DNS] %s:%u: %s (errno %d); trying again every %d ms",
                   server.bind.c_str(), port,
                   !busy              ? "bind failed"
                   : holder.empty() ? "the port is in use by another program"
                                    : "the port is in use by nanodns.elf",
                   err, server.service.port_retry_ms);
          note("not listening: errno %d%s%s", err, holder.empty() ? "" : ", port held by ",
               holder.c_str());
        }
        set_state(busy ? State::Busy : State::Failed, err, holder);
        tell(busy ? State::Busy : State::Failed, err, holder);
      }
    }
    if (config.bind6_on && v4.fd >= 0 && v6.fd < 0 && now >= v6.retry_at) {
      const int fd = open_listener(AF_INET6, config, port);
      if (fd >= 0) {
        v6.fd = fd;
        LOG_INFO("[X5GUARD:DNS] listening on [%s]:%u",
                 ip_text(AF_INET6, config.bind6).c_str(), port);
      } else {
        v6.retry_at = now + kIpv6RetryMs;
        if (!ipv6_warned)
          LOG_INFO("[X5GUARD:DNS] no IPv6 listener on [%s]:%u (errno %d); IPv4 only",
                   ip_text(AF_INET6, config.bind6).c_str(), port, -fd);
        ipv6_warned = true;
      }
    }
  }

  void drop(Listener &listener, int retry_ms) {
    if (listener.fd >= 0)
      close(listener.fd);
    listener.fd = -1;
    listener.retry_at = now_ms() + retry_ms;
    if (&listener == &v4)
      set_state(State::Starting);
  }

  /* Asks the upstream servers in turn, the one that answered last first;
     each gets an equal share of what is left of the budget. The answer is
     left in reply. */
  bool forward(const Question &question, size_t query_size, size_t *reply_size,
               uint32_t *via) {
    const size_t count = config.upstreams.size();
    const int64_t deadline = now_ms() + config.timeout_ms;
    for (size_t turn = 0; turn < count && !server.stop.load(); ++turn) {
      const size_t index = (first_upstream + turn) % count;
      const int64_t began = now_ms();
      const int64_t slice_end =
          began + (deadline - began) / static_cast<int64_t>(count - turn);
      const int fd = socket(AF_INET, SOCK_DGRAM, 0);
      if (fd < 0) {
        note("no socket for the upstream request (errno %d)", errno);
        return false;
      }
      sockaddr_in to{};
      to.sin_family = AF_INET;
      to.sin_port = htons(server.service.upstream_port);
      to.sin_addr.s_addr = config.upstreams[index];
      /* connected: the kernel drops datagrams from any other address */
      bool sent = connect(fd, reinterpret_cast<sockaddr *>(&to), sizeof(to)) == 0 &&
                  send(fd, query, query_size, MSG_DONTWAIT) ==
                      static_cast<ssize_t>(query_size);
      while (sent && !server.stop.load()) {
        const int64_t left = slice_end - now_ms();
        if (left <= 0)
          break;
        pollfd p{fd, POLLIN, 0};
        const int ready = poll(&p, 1, static_cast<int>(std::min<int64_t>(left, 100)));
        if (ready < 0 && errno != EINTR)
          break;
        if (ready <= 0)
          continue;
        const ssize_t got = recv(fd, reply, sizeof(reply), MSG_DONTWAIT);
        if (got < 0) /* e.g. the server's port is closed */
          break;
        if (reply_matches(query, question, reply, static_cast<size_t>(got))) {
          close(fd);
          first_upstream = index;
          *reply_size = static_cast<size_t>(got);
          *via = config.upstreams[index];
          return true;
        }
        /* not the answer to this request: keep waiting for it */
      }
      close(fd);
    }
    return false;
  }

  void serve(Listener &listener) {
    sockaddr_storage from{};
    socklen_t from_size = sizeof(from);
    const ssize_t got = recvfrom(listener.fd, query, sizeof(query), MSG_DONTWAIT,
                                 reinterpret_cast<sockaddr *>(&from), &from_size);
    if (got < 0) {
      if (errno == EBADF || errno == EINVAL || errno == ENOTSOCK)
        drop(listener, 1000);
      return;
    }
    Question question;
    if (!parse_query(query, static_cast<size_t>(got), &question)) {
      ++server.refused; /* no answer: nothing to bounce off this server */
      return;
    }
    ++server.requests;
    char type[16];
    std::snprintf(type, sizeof(type), "%s", type_name(question.qtype));
    if (!std::strcmp(type, "TYPE"))
      std::snprintf(type, sizeof(type), "TYPE%u", question.qtype);
    const char *name = question.name[0] ? question.name : ".";

    const Decision decision = decide(config, question);
    size_t size = 0;
    if (decision.action == Action::Override) {
      const uint8_t *a = decision.rule->addr;
      size = build_override(query, question, a, reply, kMaxPacket);
      ++server.blocked;
      note("%s %s -> %u.%u.%u.%u (%s)", type, name, a[0], a[1], a[2], a[3],
           decision.rule->mask.c_str());
    } else if (decision.action == Action::NoData) {
      size = build_empty(query, question, 0, reply, kMaxPacket);
      ++server.blocked;
      note("%s %s -> no record (%s)", type, name, decision.rule->mask.c_str());
    } else {
      const int64_t began = now_ms();
      uint32_t via = 0;
      if (forward(question, static_cast<size_t>(got), &size, &via)) {
        ++server.forwarded;
        note("%s %s via %s: rcode %u, %u answers, %lld ms", type, name,
             ip_text(AF_INET, &via).c_str(), reply[3] & 0x0Fu,
             static_cast<unsigned>(reply[6] << 8 | reply[7]),
             static_cast<long long>(now_ms() - began));
      } else {
        size = build_empty(query, question, kRcodeServFail, reply, kMaxPacket);
        ++server.failed;
        note("%s %s failed: no upstream server answered", type, name);
      }
    }
    if (size)
      sendto(listener.fd, reply, size, MSG_DONTWAIT,
             reinterpret_cast<sockaddr *>(&from), from_size);
  }

  void loop() {
    struct stat st {};
    const char *path = server.service.log_path.c_str();
    log = std::fopen(path, stat(path, &st) == 0 && st.st_size > kLogCap ? "w" : "a");
    load_config();
    int64_t status_at = now_ms() + kStatusEveryMs;
    while (!server.stop.load()) {
      const int64_t now = now_ms();
      open_listeners(now);
      if (now >= status_at) {
        write_status();
        status_at = now + kStatusEveryMs;
      }
      Listener *open[2];
      pollfd fds[2];
      nfds_t count = 0;
      for (Listener *listener : {&v4, &v6})
        if (listener->fd >= 0) {
          open[count] = listener;
          fds[count++] = {listener->fd, POLLIN, 0};
        }
      if (count == 0) {
        usleep(kPollMs * 1000);
        continue;
      }
      if (poll(fds, count, kPollMs) <= 0)
        continue;
      for (nfds_t i = 0; i < count; ++i) {
        if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
          drop(*open[i], 1000); /* e.g. the network came back after rest mode */
        else if (fds[i].revents & POLLIN)
          serve(*open[i]);
      }
    }
    for (Listener *listener : {&v4, &v6})
      if (listener->fd >= 0)
        close(listener->fd);
    note("stopped: %u requests, %u blocked, %u passed on, %u failed, %u refused",
         server.requests.load(), server.blocked.load(), server.forwarded.load(),
         server.failed.load(), server.refused.load());
    if (log)
      std::fclose(log);
  }
};

void *server_thread(void *) {
  Run run;
  run.loop();
  return nullptr;
}

} // namespace

void x5guard_dns_apply(bool enabled, const Service &service) {
  std::lock_guard<std::mutex> g(server.apply_lock);
  if (server.started == enabled)
    return; /* running and wanted, or never started and not wanted */
  if (server.started) {
    server.stop = true;
    pthread_join(server.thread, nullptr);
    server.started = false;
    set_state(State::Off);
    LOG_INFO("[X5GUARD:DNS] off");
    return;
  }
  server.service = service;
  server.stop = false;
  for (auto *counter : {&server.requests, &server.blocked, &server.forwarded,
                        &server.failed, &server.refused})
    *counter = 0;
  set_state(State::Starting);
  const int err = pthread_create(&server.thread, nullptr, server_thread, nullptr);
  server.started = err == 0;
  if (err != 0) {
    LOG_WARN("[X5GUARD:DNS] server thread not started (errno %d)", err);
    set_state(State::Failed, err);
  }
}

std::string x5guard_dns_status_json() {
  std::lock_guard<std::mutex> g(server.lock);
  char out[384];
  /* bind is an address and holder a fixed name: nothing to escape */
  std::snprintf(out, sizeof(out),
                "{\"state\":\"%s\",\"bind\":\"%s\",\"port\":%u,\"rules\":%zu,"
                "\"exceptions\":%zu,\"holder\":\"%s\",\"error\":%d,\"requests\":%u,"
                "\"blocked\":%u,\"forwarded\":%u,\"failed\":%u,\"refused\":%u}",
                kStateNames[static_cast<int>(server.state)], server.bind.c_str(),
                server.service.port, server.rules, server.exceptions,
                server.holder.c_str(), server.error, server.requests.load(),
                server.blocked.load(), server.forwarded.load(), server.failed.load(),
                server.refused.load());
  return out;
}
