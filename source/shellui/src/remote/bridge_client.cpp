/* ShellUI end of the remote bridge: its own connection to util_service (never
   the IPC_Client singletons, so web traffic cannot stall the UI thread's IPC),
   attached with BREW_UTIL_REMOTE_ATTACH, then remote_protocol frames.
   Reader thread: receives and dispatches. Writer thread: the only sender after
   the handshake. Neither touches Mono. */
#include "remote/registry.hpp"
#include "remote_internal.hpp"
#include "remote_protocol.hpp"

#include <msg.hpp>
#include <onion/ipc_server.hpp>
#include <onion/log.h>
#include <onion/system_tmp.h>
#include <onion/version.h>

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

namespace RemoteBridge::detail {
namespace {

namespace rp = remote_protocol;

struct Op {
  const char *name = nullptr;
  RemoteFn fn = nullptr;
  bool ui = false;
};
struct Registry {
  std::mutex mu;
  Op ops[64]; /* Themes r2 (integrate): 32 was full, system.power and shellmenu.rescan were lost */
};
Registry registry;

/* The link and what waits to be sent. mu is never held during I/O, so the UI
   thread may take it (reply/remote_emit) without waiting on a socket. */
struct Outbox {
  std::mutex mu;
  std::condition_variable cv;
  int fd = -1;
  uint32_t link = 0;
  bool sending = false;              /* the writer uses fd outside the lock */
  std::deque<std::string> frames;    /* encoded replies and events */
  std::string changed;               /* the latest "changed" event, encoded */
};
Outbox outbox;
constexpr size_t kMaxQueuedFrames = 64;

bool read_frame(int fd, rp::Header &h, std::string &payload) {
  uint8_t raw[rp::kHeaderSize];
  if (onion::ipc_network_recv_full(fd, raw, sizeof(raw)) !=
          static_cast<int>(sizeof(raw)) ||
      !rp::decode_header(raw, h))
    return false;
  payload.assign(h.len, '\0');
  return h.len == 0 ||
         onion::ipc_network_recv_full(fd, payload.data(),
                                      static_cast<int32_t>(h.len)) ==
             static_cast<int>(h.len);
}

bool send_all(int fd, const std::string &data) {
  return !data.empty() &&
         onion::ipc_network_send_full(fd, data.data(),
                                      static_cast<int32_t>(data.size())) ==
             static_cast<int>(data.size());
}

Op find_op(const std::string &name) {
  std::lock_guard<std::mutex> lock(registry.mu);
  for (const Op &op : registry.ops)
    if (op.name && name == op.name)
      return op;
  return {};
}

/* Connect, attach and say hello. -1 on failure; *refused when util is from
   another build (then retrying every second is pointless). */
int attach(bool *refused) {
  *refused = false;
  const int fd = onion::ipc_unix_connect(ONION_SYSTEM_TMP_UTIL_SOCKET);
  if (fd < 0)
    return -1;
  /* util answers Ping with Pong: 35 s of silence means util is stuck */
  timeval tv{35, 0};
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  IPCMessage msg{};
  msg.cmd = BREW_UTIL_REMOTE_ATTACH;
  std::strcpy(msg.msg, "{}");
  IPCMessage answer{};
  bool ok = onion::ipc_network_send_full(fd, &msg, sizeof(msg)) ==
                static_cast<int>(sizeof(msg)) &&
            onion::ipc_network_recv_full(fd, &answer, sizeof(answer)) ==
                static_cast<int>(sizeof(answer)) &&
            answer.error == 0;
  *refused = !ok; /* an older util does not know the command */
  if (ok) {
    cJSON *hello = cJSON_CreateObject();
    cJSON_AddNumberToObject(hello, "proto", rp::kProto);
    cJSON_AddStringToObject(hello, "build", ONIONHEN_VERSION);
    rp::Header h;
    std::string payload;
    ok = send_all(fd, rp::frame(rp::Type::Hello, 0,
                                onion_cjson::print_owned(hello))) &&
         read_frame(fd, h, payload) && h.type == rp::Type::Hello;
    if (ok) {
      onion_cjson::Root answer_json(payload);
      *refused = !answer_json ||
                 !onion_cjson::bool_item(answer_json.get(), "ok", false);
      ok = !*refused;
    }
  }
  if (!ok) {
    (void)shutdown(fd, SHUT_RDWR);
    onion::ipc_network_close(fd);
    return -1;
  }
  return fd;
}

void dispatch(uint32_t link, uint32_t id, const std::string &payload) {
  std::string op, args;
  int timeout_ms = 0;
  if (!rp::parse_request(payload, op, args, timeout_ms)) {
    reply(link, id, false, "bad_request");
    return;
  }
  const uint64_t deadline = now_ms() + (timeout_ms > 0 ? timeout_ms : 5000);
  std::string result, code;
  if (op == "approval") {
    if (!approval_request(link, id, args, deadline, code))
      reply(link, id, false, code);
    return;
  }
  const Op found = find_op(op);
  if (!found.fn) {
    reply(link, id, false, "unknown_op");
  } else if (found.ui) {
    if (!queue_push(link, id, found.fn, std::move(args), deadline))
      reply(link, id, false, "busy");
  } else {
    const bool ok = found.fn(args, result, code);
    reply(link, id, ok, ok ? result : code);
  }
}

void serve(int fd, uint32_t link) {
  rp::Header h;
  std::string payload;
  while (read_frame(fd, h, payload)) {
    if (h.type == rp::Type::Request)
      dispatch(link, h.id, payload);
    else if (h.type != rp::Type::Pong)
      return; /* nothing else comes from util after the handshake */
  }
}

void *reader_thread(void *) {
  while (true) {
    bool refused = false;
    const int fd = attach(&refused);
    if (fd < 0) {
      if (refused)
        LOG_WARN("[remote] util refused the bridge; retry in 30 s");
      sleep(refused ? 30 : 1);
      continue;
    }
    uint32_t link = 0;
    {
      std::lock_guard<std::mutex> lock(outbox.mu);
      outbox.fd = fd;
      link = ++outbox.link;
      outbox.frames.clear();
      outbox.changed.clear();
    }
    outbox.cv.notify_all();
    LOG_INFO("[remote] attached to util");

    serve(fd, link);

    /* Unblock the writer, wait until it no longer uses fd, then close. */
    (void)shutdown(fd, SHUT_RDWR);
    {
      std::unique_lock<std::mutex> lock(outbox.mu);
      outbox.fd = -1;
      outbox.frames.clear();
      outbox.changed.clear();
      outbox.cv.wait(lock, [] { return !outbox.sending; });
    }
    onion::ipc_network_close(fd);
    queue_clear();
    LOG_WARN("[remote] util link closed; reconnecting");
    sleep(1);
  }
  return nullptr;
}

void *writer_thread(void *) {
  uint64_t last_ping = 0;
  while (true) {
    std::deque<std::string> batch;
    int fd = -1;
    {
      std::unique_lock<std::mutex> lock(outbox.mu);
      outbox.cv.wait_for(lock, std::chrono::seconds(10), [] {
        return outbox.fd >= 0 && (!outbox.frames.empty() || !outbox.changed.empty());
      });
      if (outbox.fd < 0)
        continue;
      batch.swap(outbox.frames);
      if (!outbox.changed.empty()) {
        batch.push_back(std::move(outbox.changed));
        outbox.changed.clear();
      }
      fd = outbox.fd;
      outbox.sending = true;
    }
    /* util drops a link silent for 30 s; a ping also draws util's Pong */
    if (now_ms() - last_ping >= 10000) {
      batch.push_back(rp::frame(rp::Type::Ping, 0, {}));
      last_ping = now_ms();
    }
    for (const std::string &frame : batch)
      if (!send_all(fd, frame)) {
        (void)shutdown(fd, SHUT_RDWR); /* the reader reconnects */
        break;
      }
    {
      std::lock_guard<std::mutex> lock(outbox.mu);
      outbox.sending = false;
    }
    outbox.cv.notify_all();
  }
  return nullptr;
}

} // namespace

uint64_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000u +
         static_cast<uint64_t>(ts.tv_nsec / 1000000);
}

void reply(uint32_t link, uint32_t id, bool ok, const std::string &body) {
  std::string frame =
      ok ? rp::frame(rp::Type::Reply, id, body)
         : rp::frame(rp::Type::Reply, id,
                     rp::error_payload(body.empty() ? "internal" : body.c_str()),
                     rp::kFlagError);
  if (frame.empty()) /* a result over 1 MiB */
    frame = rp::frame(rp::Type::Reply, id, rp::error_payload("too_large"),
                      rp::kFlagError);
  {
    std::lock_guard<std::mutex> lock(outbox.mu);
    if (outbox.fd < 0 || link != outbox.link)
      return;
    outbox.frames.push_back(std::move(frame));
  }
  outbox.cv.notify_all();
}

bool start_threads() {
  pthread_t reader{}, writer{};
  if (pthread_create(&writer, nullptr, writer_thread, nullptr) != 0)
    return false;
  pthread_detach(writer);
  if (pthread_create(&reader, nullptr, reader_thread, nullptr) != 0)
    return false;
  pthread_detach(reader);
  return true;
}

} // namespace RemoteBridge::detail

void remote_register(const char *op, RemoteFn fn, bool ui_thread) {
  using namespace RemoteBridge::detail;
  if (!remote_protocol::name_ok(op) || !fn) {
    LOG_ERROR("[remote] bad op registration '%s'", op ? op : "(null)");
    return;
  }
  std::lock_guard<std::mutex> lock(registry.mu);
  Op *slot = nullptr;
  for (Op &o : registry.ops)
    if (o.name && std::strcmp(o.name, op) == 0) {
      slot = &o;
      break;
    } else if (!o.name && !slot) {
      slot = &o;
    }
  if (!slot) {
    LOG_ERROR("[remote] op table full, '%s' not registered", op);
    return;
  }
  *slot = {op, fn, ui_thread};
}

void remote_emit(const char *event, const std::string &json) {
  using namespace RemoteBridge::detail;
  std::string frame = remote_protocol::frame(
      remote_protocol::Type::Event, 0,
      remote_protocol::event_payload(event, json));
  if (frame.size() <= remote_protocol::kHeaderSize) {
    LOG_WARN("[remote] event '%s' not sent: bad name or JSON",
             event ? event : "(null)");
    return;
  }
  {
    std::lock_guard<std::mutex> lock(outbox.mu);
    if (outbox.fd < 0)
      return;
    if (std::strcmp(event, "changed") == 0)
      outbox.changed = std::move(frame);
    else if (outbox.frames.size() < kMaxQueuedFrames)
      outbox.frames.push_back(std::move(frame));
  }
  outbox.cv.notify_all();
}
