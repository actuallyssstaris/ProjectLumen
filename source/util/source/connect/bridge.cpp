/* util end of the remote bridge: ShellUI attaches on its own util_service
   connection (BREW_UTIL_REMOTE_ATTACH), API handlers call ops over it. */
#include "connect/bridge.hpp"

#include "connect/http.hpp"
#include "remote_protocol.hpp"

#include <onion/ipc_server.hpp>
#include <onion/log.h>
#include <onion/version.h>

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <sys/socket.h>
#include <sys/time.h>

namespace web {
namespace {

namespace rp = remote_protocol;

enum class SlotState { Free, Waiting, Done };
struct Slot {
  SlotState state = SlotState::Free;
  uint32_t id = 0;
  uint32_t link = 0;
  bool ok = false;
  std::string result;
};

/* mu guards the link and the slots; send_mu serialises writes on the fd.
   The link (fd + generation) only changes with both held, in that order, so
   either one is enough to read it. */
struct Bridge {
  std::mutex send_mu;
  std::mutex mu;
  std::condition_variable cv;
  int fd = -1;
  uint32_t link = 0;
  uint32_t next_id = 0;
  Slot slots[32];
};
Bridge bridge;

bool send_frame(int fd, const std::string &frame) {
  return !frame.empty() &&
         onion::ipc_network_send_full(fd, frame.data(),
                                      static_cast<int32_t>(frame.size())) ==
             static_cast<int>(frame.size());
}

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

/* Fails every call still waiting on `link`. */
void fail_link(uint32_t link) {
  for (Slot &s : bridge.slots)
    if (s.state == SlotState::Waiting && s.link == link) {
      s.state = SlotState::Done;
      s.ok = false;
      s.result = "shellui_unavailable";
    }
  bridge.cv.notify_all();
}

void on_reply(const rp::Header &h, std::string &payload) {
  std::lock_guard<std::mutex> lock(bridge.mu);
  for (Slot &s : bridge.slots)
    if (s.state == SlotState::Waiting && s.id == h.id) {
      s.ok = !(h.flags & rp::kFlagError);
      s.result = s.ok ? std::move(payload) : rp::error_code(payload);
      s.state = SlotState::Done;
      bridge.cv.notify_all();
      return;
    }
  /* a call that already timed out: dropped */
}

void on_event(const std::string &payload) {
  std::string event, data;
  if (rp::parse_event(payload, event, data))
    sse_broadcast(event.c_str(), data);
}

/* The Hello exchange; false when this ShellUI module is from another build. */
bool handshake(int fd) {
  rp::Header h;
  std::string payload;
  if (!read_frame(fd, h, payload) || h.type != rp::Type::Hello)
    return false;
  onion_cjson::Root hello(payload);
  const bool same =
      hello && onion_cjson::int_item(hello.get(), "proto", 0) == rp::kProto &&
      std::strcmp(onion_cjson::string_item(hello.get(), "build", ""),
                  ONIONHEN_VERSION) == 0;
  if (!same)
    LOG_WARN("[remote] ShellUI from another build attached (%s); refused",
             hello ? onion_cjson::string_item(hello.get(), "build", "?") : "?");
  send_frame(fd, rp::frame(rp::Type::Hello, 0,
                           same ? "{\"ok\":true}" : "{\"ok\":false}"));
  return same;
}

} // namespace

bool bridge_connected() {
  std::lock_guard<std::mutex> lock(bridge.mu);
  return bridge.fd >= 0;
}

bool bridge_call(const char *op, const std::string &args_json,
                 std::string &result_json, int timeout_ms) {
  const std::string payload = rp::request_payload(op, args_json, timeout_ms);
  if (payload.empty() || payload.size() > rp::kMaxPayload) {
    result_json = "bad_request";
    return false;
  }
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);

  std::unique_lock<std::mutex> lock(bridge.mu);
  if (bridge.fd < 0) {
    result_json = "shellui_unavailable";
    return false;
  }
  Slot *slot = nullptr;
  for (Slot &s : bridge.slots)
    if (s.state == SlotState::Free) {
      slot = &s;
      break;
    }
  if (!slot) {
    result_json = "shellui_busy";
    return false;
  }
  if (++bridge.next_id == 0)
    ++bridge.next_id;
  *slot = Slot{SlotState::Waiting, bridge.next_id, bridge.link, false, {}};
  const std::string frame = rp::frame(rp::Type::Request, slot->id, payload);
  const uint32_t link = bridge.link;
  lock.unlock();

  {
    std::lock_guard<std::mutex> send(bridge.send_mu);
    /* the link may have been replaced meanwhile: then the slot is failed */
    if (bridge.link == link && bridge.fd >= 0 && !send_frame(bridge.fd, frame))
      (void)shutdown(bridge.fd, SHUT_RDWR); /* the reader sees it and fails us */
  }

  lock.lock();
  bridge.cv.wait_until(lock, deadline,
                  [slot] { return slot->state == SlotState::Done; });
  const bool done = slot->state == SlotState::Done;
  const bool ok = done && slot->ok;
  result_json = done ? std::move(slot->result) : "shellui_timeout";
  *slot = Slot{};
  return ok;
}

void bridge_serve(int fd) {
  /* 30 s without a frame (ShellUI pings every 10 s) or a stuck send: drop. */
  timeval tv{30, 0};
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  if (handshake(fd)) {
    uint32_t link = 0;
    {
      std::lock_guard<std::mutex> send(bridge.send_mu);
      std::lock_guard<std::mutex> lock(bridge.mu);
      if (bridge.fd >= 0) {
        /* one ShellUI: a new attach replaces the old link */
        (void)shutdown(bridge.fd, SHUT_RDWR);
        fail_link(bridge.link);
      }
      bridge.fd = fd;
      link = ++bridge.link;
    }
    LOG_INFO("[remote] ShellUI attached");
    sse_broadcast("shellui", "{\"online\":true}");

    rp::Header h;
    std::string payload;
    while (read_frame(fd, h, payload)) {
      if (h.type == rp::Type::Reply) {
        on_reply(h, payload);
      } else if (h.type == rp::Type::Event) {
        on_event(payload);
      } else if (h.type == rp::Type::Ping) {
        /* only when nobody is sending: a send in progress shows we are alive,
           and the reader must never wait for a writer */
        std::unique_lock<std::mutex> send(bridge.send_mu, std::try_to_lock);
        if (send && bridge.link == link)
          send_frame(fd, rp::frame(rp::Type::Pong, 0, {}));
      } else {
        break; /* Hello/Request/Pong do not come from ShellUI after attach */
      }
    }

    bool was_current = false;
    {
      std::lock_guard<std::mutex> send(bridge.send_mu);
      std::lock_guard<std::mutex> lock(bridge.mu);
      if (bridge.link == link) {
        bridge.fd = -1;
        fail_link(link);
        was_current = true;
      }
    }
    if (was_current) {
      LOG_INFO("[remote] ShellUI detached");
      sse_broadcast("shellui", "{\"online\":false}");
    }
  }
  (void)shutdown(fd, SHUT_RDWR);
}

} // namespace web
