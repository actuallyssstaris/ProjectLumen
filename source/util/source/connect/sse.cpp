/* Server-Sent Events: one shared ring of the last 32 events; each stream
   keeps a cursor and gets `resync` when it fell further behind. */
#include "connect/server_internal.hpp"

#include <chrono>
#include <condition_variable>

namespace web {
namespace {

constexpr int kHeartbeatSec = 15;

struct Events {
  std::mutex mu;
  std::condition_variable cv;
  EventRing ring;
} events;

} // namespace

uint64_t EventRing::publish(std::string frame) {
  frames_[head_ % kSize] = std::move(frame);
  return ++head_;
}

bool EventRing::since(uint64_t &cursor, std::vector<std::string> &out) const {
  out.clear();
  if (cursor > head_ || head_ - cursor > static_cast<uint64_t>(kSize)) {
    cursor = head_;
    return false;
  }
  for (; cursor < head_; ++cursor)
    out.push_back(frames_[cursor % kSize]);
  return true;
}

std::string sse_frame(const char *event, const std::string &json) {
  std::string out = "event: ";
  for (const char *p = event; p && *p; ++p)
    if (*p != '\r' && *p != '\n')
      out += *p;
  out += "\n";
  size_t at = 0; /* every line of the payload gets its own data: field */
  do {
    const size_t nl = json.find_first_of("\r\n", at);
    out += "data: " + json.substr(at, nl == std::string::npos ? std::string::npos : nl - at) + "\n";
    at = nl == std::string::npos ? nl : nl + 1;
  } while (at != std::string::npos && at < json.size());
  return out + "\n";
}

void sse_broadcast(const char *event, const std::string &json) {
  std::string frame = sse_frame(event, json);
  {
    std::lock_guard<std::mutex> g(events.mu);
    events.ring.publish(std::move(frame));
  }
  events.cv.notify_all();
}

void sse_wake_all() { events.cv.notify_all(); }

void sse_handler(Request &req, Response &res) {
  if (req.method == Method::Head) {
    res.content_type = "text/event-stream";
    return;
  }
  if (!conn_mark_stream(*req.conn))
    fail(res, 503, "too_many_streams", "Too many event streams are open");
}

void sse_run(Conn &conn) {
  Response head;
  head.content_type = "text/event-stream";
  head.headers.emplace_back("Cache-Control", "no-store");
  head.headers.emplace_back("X-Accel-Buffering", "no");
  std::string out = serialize_head(head, -1, true) + "retry: 2000\n\n" + sse_frame("ready", "{}");
  uint64_t cursor;
  {
    std::lock_guard<std::mutex> g(events.mu);
    cursor = events.ring.head();
  }
  auto last_send = std::chrono::steady_clock::now();
  std::vector<std::string> frames;
  while (true) {
    if (!out.empty()) {
      if (!conn_send(conn, out.data(), out.size()))
        return;
      out.clear();
      last_send = std::chrono::steady_clock::now();
    }
    {
      std::unique_lock<std::mutex> g(events.mu);
      /* 1 s steps: a closed tab (FIN) frees its stream slot quickly */
      events.cv.wait_for(g, std::chrono::seconds(1), [&] { return events.ring.head() != cursor; });
      if (!events.ring.since(cursor, frames))
        out = sse_frame("resync", "{}");
    }
    for (const std::string &f : frames)
      out += f;
    if (conn_peer_gone(conn))
      return;
    if (out.empty() && std::chrono::steady_clock::now() - last_send >=
                           std::chrono::seconds(kHeartbeatSec))
      out = ": ping\n\n";
  }
}

} // namespace web
