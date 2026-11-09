#pragma once

/* Remote bridge between util (web server) and the ShellUI module.
 *
 * ShellUI connects to util_service, sends BREW_UTIL_REMOTE_ATTACH, and after
 * util's ok both ends switch that connection to these frames:
 *   16-byte header, little-endian: u32 magic 'AKRB' | u16 type | u16 flags |
 *   u32 id | u32 len, then len bytes of JSON (len <= kMaxPayload).
 *
 *   Hello    ShellUI -> util {"proto":1,"build":"..."}; util answers Hello
 *            {"ok":bool} (false: the builds differ, ShellUI waits before retry)
 *   Request  util -> ShellUI {"op":"...","args":{...},"timeout_ms":N}
 *   Reply    ShellUI -> util, same id: the op's result JSON, or with
 *            kFlagError {"code":"..."}
 *   Event    ShellUI -> util, id 0: {"event":"...","data":{...}}
 *   Ping     ShellUI -> util every 10 s of silence; util answers Pong
 *
 * Pure code (no sockets): host-tested in util/tests/test_remote_protocol.cpp. */

#include "onion_cjson.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace remote_protocol {

constexpr uint32_t kMagic = 0x42524B41u; /* "AKRB" in memory order */
constexpr size_t kHeaderSize = 16;
constexpr uint32_t kMaxPayload = 1u << 20;
constexpr int kProto = 1;
constexpr uint16_t kFlagError = 1;

enum class Type : uint16_t {
  Hello = 1,
  Request = 2,
  Reply = 3,
  Event = 4,
  Ping = 5,
  Pong = 6
};

struct Header {
  Type type = Type::Ping;
  uint16_t flags = 0;
  uint32_t id = 0;
  uint32_t len = 0;
};

inline bool type_ok(uint16_t type) {
  return type >= static_cast<uint16_t>(Type::Hello) &&
         type <= static_cast<uint16_t>(Type::Pong);
}

inline void put_le(uint8_t *out, uint32_t value, int bytes) {
  for (int i = 0; i < bytes; ++i)
    out[i] = static_cast<uint8_t>(value >> (8 * i));
}

inline uint32_t get_le(const uint8_t *in, int bytes) {
  uint32_t value = 0;
  for (int i = 0; i < bytes; ++i)
    value |= static_cast<uint32_t>(in[i]) << (8 * i);
  return value;
}

inline bool encode_header(const Header &h, uint8_t *out) {
  if (!out || !type_ok(static_cast<uint16_t>(h.type)) || h.len > kMaxPayload)
    return false;
  put_le(out, kMagic, 4);
  put_le(out + 4, static_cast<uint16_t>(h.type), 2);
  put_le(out + 6, h.flags, 2);
  put_le(out + 8, h.id, 4);
  put_le(out + 12, h.len, 4);
  return true;
}

/* False for a wrong magic, an unknown type or a length over the cap: the
   receiver drops the connection and never allocates from such a header. */
inline bool decode_header(const uint8_t *in, Header &h) {
  if (!in || get_le(in, 4) != kMagic)
    return false;
  const uint16_t type = static_cast<uint16_t>(get_le(in + 4, 2));
  const uint32_t len = get_le(in + 12, 4);
  if (!type_ok(type) || len > kMaxPayload)
    return false;
  h.type = static_cast<Type>(type);
  h.flags = static_cast<uint16_t>(get_le(in + 6, 2));
  h.id = get_le(in + 8, 4);
  h.len = len;
  return true;
}

/* Header + payload, ready for one send; empty when the payload is too big. */
inline std::string frame(Type type, uint32_t id, const std::string &payload,
                         uint16_t flags = 0) {
  uint8_t header[kHeaderSize];
  if (payload.size() > kMaxPayload ||
      !encode_header({type, flags, id, static_cast<uint32_t>(payload.size())},
                     header))
    return {};
  std::string out(reinterpret_cast<const char *>(header), kHeaderSize);
  out += payload;
  return out;
}

/* Op, event and error names: 1..48 of [a-z0-9._], so they need no escaping
   and cannot smuggle anything into logs or JSON. */
inline bool name_ok(const char *name) {
  if (!name || !*name)
    return false;
  size_t n = 0;
  for (const char *p = name; *p; ++p, ++n) {
    const char c = *p;
    if (n >= 48 || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                     c == '.' || c == '_'))
      return false;
  }
  return true;
}

namespace detail {
/* {"<name_key>":name,"<data_key>":json(+ timeout_ms)}; empty on bad input. */
inline std::string wrap(const char *name_key, const char *name,
                        const char *data_key, const std::string &json,
                        int timeout_ms) {
  if (!name_ok(name))
    return {};
  cJSON *data = json.empty() ? cJSON_CreateObject()
                             : onion_cjson::parse_exact(json.data(), json.size());
  cJSON *root = data ? cJSON_CreateObject() : nullptr;
  if (!root) {
    cJSON_Delete(data);
    return {};
  }
  cJSON_AddStringToObject(root, name_key, name);
  cJSON_AddItemToObject(root, data_key, data);
  if (timeout_ms > 0)
    cJSON_AddNumberToObject(root, "timeout_ms", timeout_ms);
  return onion_cjson::print_owned(root);
}

inline bool unwrap(const std::string &payload, const char *name_key,
                   const char *data_key, std::string &name, std::string &json,
                   int *timeout_ms) {
  onion_cjson::Root root(payload);
  const char *got = root ? onion_cjson::string_item(root.get(), name_key, nullptr)
                         : nullptr;
  if (!got || !name_ok(got))
    return false;
  const cJSON *data = onion_cjson::item(root.get(), data_key);
  name = got;
  json = data ? onion_cjson::Printed(data).str() : "{}";
  if (timeout_ms)
    *timeout_ms = onion_cjson::int_item(root.get(), "timeout_ms", 0);
  return true;
}
} // namespace detail

inline std::string request_payload(const char *op, const std::string &args,
                                   int timeout_ms) {
  return detail::wrap("op", op, "args", args, timeout_ms);
}
inline bool parse_request(const std::string &payload, std::string &op,
                          std::string &args, int &timeout_ms) {
  return detail::unwrap(payload, "op", "args", op, args, &timeout_ms);
}

inline std::string event_payload(const char *event, const std::string &data) {
  return detail::wrap("event", event, "data", data, 0);
}
inline bool parse_event(const std::string &payload, std::string &event,
                        std::string &data) {
  return detail::unwrap(payload, "event", "data", event, data, nullptr);
}

/* {"code":"..."}; a code that is not a plain name becomes "internal". */
inline std::string error_payload(const char *code) {
  return std::string("{\"code\":\"") + (name_ok(code) ? code : "internal") +
         "\"}";
}
inline std::string error_code(const std::string &payload) {
  onion_cjson::Root root(payload);
  const char *code = root ? onion_cjson::string_item(root.get(), "code", nullptr)
                          : nullptr;
  return code && name_ok(code) ? code : "internal";
}

} // namespace remote_protocol
