/* /api/v1/trophies: the foreground user's trophy sets, their trophies and
   icons, and unlocking or locking them. ShellUI does the trophy work (ops trophies.*,
   shellui/src/remote/trophies_remote.cpp, the same calls as its menus on the
   TV). Sets are named by their NP communication id only, never paths. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "remote_trophies.hpp"

extern "C" {
#include <mc4/base64.h>
}

#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

constexpr int kReadMs = 30000;    /* the first list reads every set's name */
constexpr int kIconMs = 10000;
constexpr int kUnlockMs = 120000; /* then 202 and the SSE carries on */

/* The ops' own codes, then bridge_fail for the rest. */
void trophy_fail(Response &res, const std::string &code) {
  if (code == "no_user")
    fail(res, 409, "no_user", "Nobody is signed in on the PS5.");
  else if (code == "unsupported")
    fail(res, 501, "unsupported", "This PS5's trophy service lacks a call this needs.");
  else if (code == "busy")
    fail(res, 409, "busy", "Another trophy unlock or lock is still running.");
  else if (code == "not_found")
    fail(res, 404, "not_found", "No such trophy set or trophy for the signed-in user.");
  else
    bridge_fail(res, code);
}

/* bridge_json with trophy_fail's codes. Takes @args. */
bool call(Response &res, const char *op, cJSON *args, int timeout_ms, Json *out) {
  std::string reply;
  const bool done = bridge_call(op, onion_cjson::print_owned(args), reply, timeout_ms);
  Json root = json(done ? onion_cjson::parse_exact(reply.data(), reply.size()) : nullptr);
  if (!done)
    trophy_fail(res, reply);
  else if (!root)
    fail(res, 502, "bad_reply", "The console sent an unreadable reply.");
  *out = std::move(root);
  return static_cast<bool>(*out);
}

bool set_param(const Request &req, Response &res, std::string *id) {
  if (!text_param(req, res, "id", id))
    return false;
  if (remote_trophies::valid_set_id(*id))
    return true;
  fail(res, 400, "invalid_id", "A trophy set id looks like NPWR12345_00.");
  return false;
}

void add_icon(cJSON *o, const std::string &url) {
  cJSON_AddStringToObject(o, "icon", url.c_str());
}

void list_sets(Request &, Response &res) {
  Json data = json(nullptr);
  if (!call(res, "trophies.titles", cJSON_CreateObject(), kReadMs, &data))
    return;
  cJSON *item = nullptr;
  cJSON_ArrayForEach(item, onion_cjson::item(data.get(), "items")) {
    add_icon(item, "/api/v1/trophies/" +
                       std::string(onion_cjson::string_item(item, "id", "")) + "/icon");
  }
  ok(res, data.release());
}

void get_set(Request &req, Response &res) {
  std::string id;
  if (!set_param(req, res, &id))
    return;
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "id", id.c_str());
  Json data = json(nullptr);
  if (!call(res, "trophies.title", args, kReadMs, &data))
    return;
  const std::string base = "/api/v1/trophies/" + id;
  add_icon(data.get(), base + "/icon");
  cJSON *item = nullptr;
  cJSON_ArrayForEach(item, onion_cjson::item(data.get(), "trophies")) {
    add_icon(item, base + "/trophies/" +
                       std::to_string(onion_cjson::int_item(item, "id", 0)) + "/icon");
  }
  ok(res, data.release());
}

void send_icon(Request &req, Response &res, bool trophy) {
  std::string id, number;
  if (!set_param(req, res, &id))
    return;
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "id", id.c_str());
  if (trophy) {
    if (!text_param(req, res, "trophy", &number, 4)) {
      cJSON_Delete(args);
      return;
    }
    char *end = nullptr;
    const long n = std::strtol(number.c_str(), &end, 10);
    if (*end || number[0] < '0' || number[0] > '9' || n > remote_trophies::kMaxTrophyId) {
      cJSON_Delete(args);
      fail(res, 400, "invalid_id", "A trophy id is a number from 0 to 4095.");
      return;
    }
    cJSON_AddNumberToObject(args, "trophy", static_cast<double>(n));
  }
  Json data = json(nullptr);
  if (!call(res, "trophies.icon", args, kIconMs, &data))
    return;
  const char *b64 = onion_cjson::string_item(data.get(), "png", "");
  size_t size = 0;
  unsigned char *png =
      base64_decode(reinterpret_cast<const unsigned char *>(b64), std::strlen(b64), &size);
  std::string body = png ? std::string(reinterpret_cast<char *>(png), size) : std::string();
  std::free(png);
  if (!remote_trophies::is_png(body)) {
    fail(res, 404, "not_found", "No icon for this trophy.");
    return;
  }
  res.status = 200;
  res.content_type = "image/png";
  res.headers.emplace_back("Cache-Control", "private, max-age=86400");
  res.body = std::move(body);
}

void set_icon(Request &req, Response &res) { send_icon(req, res, false); }
void trophy_icon(Request &req, Response &res) { send_icon(req, res, true); }

/* Starts the job in ShellUI (op trophies.unlock or trophies.lock), then
   follows it from this connection's thread (never ShellUI's) and answers the
   per-id results. */
void change(Request &req, Response &res, const char *op) {
  std::string id, error;
  if (!set_param(req, res, &id))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  bool all = false;
  std::vector<int> ids;
  if (!remote_trophies::parse_unlock(body.get(), &all, &ids, &error)) {
    fail(res, 400, "invalid_value", error.c_str());
    return;
  }
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "id", id.c_str());
  if (all) {
    cJSON_AddTrueToObject(args, "all");
  } else {
    cJSON *list = cJSON_AddArrayToObject(args, "ids");
    for (const int n : ids)
      cJSON_AddItemToArray(list, cJSON_CreateNumber(n));
  }
  Json started = json(nullptr);
  if (!call(res, op, args, kIconMs, &started))
    return;
  const int number = onion_cjson::int_item(started.get(), "job", 0);
  Json job = json(nullptr);
  for (int waited = 0; waited < kUnlockMs; waited += 250) {
    usleep(250 * 1000);
    cJSON *poll = cJSON_CreateObject();
    cJSON_AddNumberToObject(poll, "job", number);
    if (!call(res, "trophies.job", poll, kIconMs, &job))
      return;
    if (cJSON_IsTrue(onion_cjson::item(job.get(), "finished")))
      break;
  }
  const bool finished = cJSON_IsTrue(onion_cjson::item(job.get(), "finished"));
  ok(res, job.release(), finished ? 200 : 202);
}

void unlock(Request &req, Response &res) { change(req, res, "trophies.unlock"); }
void lock(Request &req, Response &res) { change(req, res, "trophies.lock"); }

} // namespace

void register_trophies() {
  route(Method::Get, "/api/v1/trophies", Authed, list_sets);
  route(Method::Get, "/api/v1/trophies/{id}", Authed, get_set);
  route(Method::Get, "/api/v1/trophies/{id}/icon", Authed, set_icon);
  route(Method::Get, "/api/v1/trophies/{id}/trophies/{trophy}/icon", Authed, trophy_icon);
  /* Dangerous: they change the player's trophy record, as the TV asks before
     Unlock All. */
  route(Method::Post, "/api/v1/trophies/{id}/unlock", Authed | Mutating | Dangerous, unlock);
  route(Method::Post, "/api/v1/trophies/{id}/lock", Authed | Mutating | Dangerous, lock);
}

} // namespace web::api
