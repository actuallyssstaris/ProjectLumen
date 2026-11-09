#include "api_common.hpp"

#include "connect/bridge.hpp"

#include <climits>
#include <cstdlib>
#include <cstring>

namespace web::api {
namespace {

struct BridgeError {
  const char *code;
  int status;
  const char *message;
};

/* bridge_call's error codes (B2) and the ShellUI ops' own (B3). */
const BridgeError kBridgeErrors[] = {
    {"shellui_unavailable", 503, "The console UI is not connected."},
    {"shellui_timeout", 504, "The console did not answer in time."},
    {"shellui_busy", 503, "The console is busy; try again."},
    {"bad_request", 400, "The console refused this request."},
    {"not_found", 404, "Not found on the console; reload the page."},
    {"console_only", 409, "Do this on your PS5."},
    {"pin_locked", 423, "The Toolbox PIN lock is on; unlock it on your PS5."},
    {"approval_required", 403, "Approve this device on your PS5 first."},
    {"not_actionable", 400, "This row cannot be changed."},
    {"busy", 409, "The console is busy; try again."},
    {"approval_busy", 409, "A request is already waiting on the PS5."},
    {"row_gone", 404, "That option changed on the console; reload the page."},
    {"in_game", 409, "Close the game first; the Shell Menu is read-only in games."},
    {"other_running", 409, "Another game runs; close it first."},
    {"not_running", 409, "That is not running."},
    {"invalid_icon", 400, "That icon is not one of the console's symbols."},
    {"unavailable", 503, "The HEN service for this is not running."},
    {"unknown_op", 501, "The console's HEN is a different build; reload the page."},
    {"internal", 500, "The console could not do it."},
};

} // namespace

void bridge_fail(Response &res, const std::string &code) {
  for (const auto &e : kBridgeErrors)
    if (code == e.code) {
      fail(res, e.status, e.code, e.message);
      return;
    }
  fail(res, 422, code.empty() ? "failed" : code.c_str(), "The console refused.");
}

Json json_body(const Request &req, Response &res) {
  Json root = json(onion_cjson::parse_exact(req.body.data(), req.body.size()));
  if (!cJSON_IsObject(root.get())) {
    fail(res, 400, "invalid_json", "The body must be a JSON object.");
    return json(nullptr);
  }
  return root;
}

bool bridge_json(Response &res, const char *op, cJSON *args, int timeout_ms,
                 cJSON **out) {
  const std::string text = onion_cjson::print_owned(args ? args : cJSON_CreateObject());
  std::string reply;
  if (!bridge_call(op, text, reply, timeout_ms)) {
    bridge_fail(res, reply);
    return false;
  }
  Json root = json(onion_cjson::parse_exact(reply.data(), reply.size()));
  if (!root) {
    fail(res, 502, "bad_reply", "The console sent an unreadable reply.");
    return false;
  }
  *out = root.release();
  return true;
}

void bridge_answer(Response &res, const char *op, cJSON *args, int timeout_ms) {
  cJSON *data = nullptr;
  if (bridge_json(res, op, args, timeout_ms, &data))
    ok(res, data);
}

bool trusted(const Request &req) { return req.approved || pin_set(); }

bool require_trusted(const Request &req, Response &res) {
  if (trusted(req))
    return true;
  bridge_fail(res, "approval_required");
  return false;
}

void changed(const char *domain) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "domain", domain);
  sse_broadcast("changed", onion_cjson::print_owned(root));
}

bool text_param(const Request &req, Response &res, const char *name,
                std::string *out, size_t max_len) {
  const auto it = req.params.find(name);
  const std::string value = it == req.params.end() ? std::string() : it->second;
  bool good = !value.empty() && value.size() <= max_len && value != "." &&
              value != "..";
  for (const char c : value)
    good = good && static_cast<unsigned char>(c) >= 0x20 && c != 0x7f &&
           c != '/' && c != '\\';
  if (!good) {
    fail(res, 400, "invalid_param", "A path parameter is not valid.");
    return false;
  }
  *out = value;
  return true;
}

bool task_param(const Request &req, Response &res, uint32_t current,
                uint32_t *out) {
  const auto it = req.params.find("id");
  char *end = nullptr;
  const unsigned long id =
      it == req.params.end() ? 0 : std::strtoul(it->second.c_str(), &end, 10);
  if (!id || !end || *end || id > UINT32_MAX || id != current) {
    fail(res, 404, "not_found", "No such task.");
    return false;
  }
  *out = static_cast<uint32_t>(id);
  return true;
}

} // namespace web::api
