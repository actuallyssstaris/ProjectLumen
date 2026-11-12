/* Shared by the server tests: a fake game, and requests without a socket. */
#pragma once

#include "memdbg/test.hpp"
#include "server/fakes.hpp"
#include "server/json.hpp"
#include "server/server.hpp"

#include <string>
#include <vector>

namespace memdbg_test {

using memdbg::json::Value;

struct Reply {
  int status = 0;
  Value json;
  memdbg::http::Response raw;

  /* A member as text ("" when absent): strings as they are, numbers as written. */
  std::string text(const char *key) const {
    const Value *value = json.find(key);
    return value ? value->text() : "";
  }
  bool flag(const char *key) const {
    const Value *value = json.find(key);
    return value && value->is_bool() && value->boolean();
  }
  bool has(const char *key) const { return json.find(key) != nullptr; }
  const Value &at(const char *key) const {
    static const Value none;
    const Value *value = json.find(key);
    return value ? *value : none;
  }
};

/* Goes through the real request parser, so targets and bodies are exercised too. */
inline Reply call(memdbg::Server &server, const std::string &method, const std::string &target,
                  const std::string &body = "") {
  const std::string wire = method + " " + target + " HTTP/1.1\r\nContent-Length: " +
                           std::to_string(body.size()) + "\r\n\r\n" + body;
  memdbg::http::Request request;
  Reply reply;
  if (memdbg::http::parse_request(wire, {}, request).state != memdbg::http::ParseState::Complete)
    return reply;
  reply.raw = server.handle(request);
  reply.status = reply.raw.status;
  std::string error;
  if (!reply.raw.body.empty() && !memdbg::json::parse(reply.raw.body, reply.json, error))
    reply.status = -1; /* every reply must be valid JSON */
  return reply;
}

/* A game with a writable block at 0x10000, code at 0x20000 and a second
 * system process without memory. */
struct Game {
  memdbg::FakeMemory memory;
  memdbg::api::FakeProcesses processes;
  memdbg::api::FakeBackend backend;

  Game() {
    memory.map(0x10000, std::vector<uint8_t>(256, 0), memdbg::kRead | memdbg::kWrite, "anon:heap");
    memory.map(0x20000, {0x48, 0x8b, 0x05, 0x05, 0x90, 0x48, 0x8b, 0x77, 0x05},
               memdbg::kRead | memdbg::kExecute, "executable");
    processes.add({10, "SceShellUI", ""}, nullptr);
    processes.add({42, "eboot.bin", "PPSA01234"}, &memory);
  }
  /* Through FakeMemory's own lock: jobs read while the tests write. */
  void put(size_t offset, const void *bytes, size_t size) { memory.write(0x10000 + offset, bytes, size); }
  void put8(size_t offset, uint8_t value) { put(offset, &value, 1); }
  void put32(size_t offset, uint32_t value) { put(offset, &value, 4); }
  uint32_t get32(size_t offset) {
    uint32_t value = 0;
    memory.read(0x10000 + offset, &value, 4);
    return value;
  }
};

inline std::string attach(memdbg::Server &server) {
  return call(server, "POST", "/api/v1/attach", "{\"pid\":42}").text("session");
}

} // namespace memdbg_test
