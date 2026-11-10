#include "test_harness.h"

#include "connect/api.hpp"
#include "connect/server_internal.hpp"

#include "onion_cjson.hpp"

#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace web::api {

bool text_param(const Request &req, Response &res, const char *name,
                std::string *out, size_t max_len) {
  const auto it = req.params.find(name);
  if (it == req.params.end() || it->second.empty() ||
      it->second.size() > max_len) {
    fail(res, 400, "invalid_param", "Invalid path parameter");
    return false;
  }
  *out = it->second;
  return true;
}

} // namespace web::api

namespace {

using namespace web;

std::string test_dir;

void reset_table() {
  devices().revoke_all();
  devices().set_path_for_tests(test_dir + "/devices.json");
  devices().set_default_days(30);
}

void make_test_dir() {
  char pattern[] = "/tmp/onion-devices-XXXXXX";
  char *made = mkdtemp(pattern);
  if (made)
    test_dir = made;
}

void remove_test_dir() {
  devices().revoke_all();
  if (!test_dir.empty())
    rmdir(test_dir.c_str());
}

std::string cookie_token(const Response &res) {
  for (const auto &header : res.headers) {
    if (header.first != "Set-Cookie" || header.second.rfind("akd=", 0) != 0)
      continue;
    const size_t end = header.second.find(';');
    return header.second.substr(4, end == std::string::npos ? std::string::npos
                                                           : end - 4);
  }
  return {};
}

bool call(Method method, const std::string &path, Request &req, Response &res) {
  const Route *route = nullptr;
  std::string allow;
  if (global_router().match(method, path, &route, req.params, allow) !=
      Router::Match::Found)
    return false;
  req.method = method;
  req.path = path;
  route->handler(req, res);
  return true;
}

bool add_routes() {
  static bool added = false;
  if (!added) {
    api::register_devices();
    added = true;
  }
  return added;
}

Request device_request(const std::string &path, const char *agent) {
  Request req;
  req.client_ip = "192.168.0.50";
  req.path = path;
  req.headers["user-agent"] = agent;
  return req;
}

const cJSON *body_data(const Response &res) {
  static onion_cjson::Root *root = nullptr;
  delete root;
  root = new onion_cjson::Root(res.body);
  return root ? onion_cjson::item(root->get(), "data") : nullptr;
}

int test_pair_and_lookup() {
  reset_table();
  devices().set_default_days(7);
  std::string token, id;
  long long expires = -1;
  const long long now = 1700000000;
  TEST_ASSERT_TRUE(devices().pair("Chrome on Windows", "192.168.0.5", now,
                                  &token, &id, &expires));
  TEST_ASSERT_EQ_INT(64, static_cast<int>(token.size()));
  TEST_ASSERT_EQ_INT(16, static_cast<int>(id.size()));
  const std::string expected_id = token.substr(0, 16);
  TEST_ASSERT_STREQ(expected_id.c_str(), id.c_str());
  TEST_ASSERT_EQ_U64(now + 7LL * 24 * 3600,
                     static_cast<unsigned long long>(expires));

  DeviceTable::Device device;
  TEST_ASSERT_TRUE(devices().lookup(token, now + 10, &device));
  TEST_ASSERT_STREQ(id.c_str(), device.id.c_str());
  TEST_ASSERT_STREQ("Chrome on Windows", device.label.c_str());
  TEST_ASSERT_STREQ("192.168.0.5", device.ip.c_str());
  TEST_ASSERT_TRUE(!devices().lookup(token, expires, &device));
  TEST_ASSERT_TRUE(!devices().lookup("0", now, &device));

  const std::string other = token.substr(0, 63) + (token[63] == 'a' ? 'b' : 'a');
  TEST_ASSERT_TRUE(!devices().lookup(other, now, &device));

  devices().set_default_days(0);
  std::string never_token, never_id;
  long long never_expires = -1;
  TEST_ASSERT_TRUE(devices().pair("Firefox on Linux", "192.168.0.6", now,
                                  &never_token, &never_id, &never_expires));
  TEST_ASSERT_EQ_INT(0, static_cast<int>(never_expires));
  TEST_ASSERT_TRUE(devices().lookup(never_token, now + 3650LL * 24 * 3600,
                                    &device));
  return 0;
}

int test_prune_and_limit() {
  reset_table();
  devices().set_default_days(7);
  std::string token, id;
  const long long now = 1700000000;
  TEST_ASSERT_TRUE(devices().pair("Old", "10.0.0.1", now, &token, &id));
  const std::string old_id = id;
  std::string next_token, next_id;
  TEST_ASSERT_TRUE(devices().pair("New", "10.0.0.2", now + 8LL * 24 * 3600,
                                  &next_token, &next_id));
  TEST_ASSERT_EQ_INT(1, static_cast<int>(devices().count(now + 8LL * 24 * 3600)));
  TEST_ASSERT_TRUE(!devices().lookup(token, now + 8LL * 24 * 3600, nullptr));

  reset_table();
  devices().set_default_days(0);
  std::string first_id, last_id;
  for (int i = 0; i < 17; ++i) {
    std::string made_token, made_id;
    const std::string label = "Device " + std::to_string(i);
    TEST_ASSERT_TRUE(devices().pair(label, "10.0.0.1", now + i, &made_token,
                                    &made_id));
    if (i == 0)
      first_id = made_id;
    last_id = made_id;
  }
  TEST_ASSERT_EQ_INT(16, static_cast<int>(devices().count(now + 100)));
  const std::vector<DeviceTable::Device> listed = devices().list(now + 100);
  TEST_ASSERT_STREQ(last_id.c_str(), listed.back().id.c_str());
  bool found_first = false;
  for (const DeviceTable::Device &device : listed)
    found_first = found_first || device.id == first_id;
  TEST_ASSERT_TRUE(!found_first);
  return 0;
}

int test_revoke_and_pin() {
  reset_table();
  devices().set_default_days(0);
  std::string token, id;
  TEST_ASSERT_TRUE(devices().pair("Browser", "10.0.0.1", 1700000000, &token,
                                  &id));
  TEST_ASSERT_TRUE(devices().revoke(id));
  TEST_ASSERT_TRUE(!devices().lookup(token, 1700000000, nullptr));
  TEST_ASSERT_TRUE(!devices().revoke(id));

  std::string second_token, second_id;
  TEST_ASSERT_TRUE(devices().pair("Browser", "10.0.0.1", 1700000000,
                                  &second_token, &second_id));
  /* a PIN change on the PS5 forgets every pair through revoke_all; set_pin
     alone keeps them (connect_devices.startup_pin) */
  devices().revoke_all();
  TEST_ASSERT_TRUE(!devices().lookup(second_token, 1700000000, nullptr));
  TEST_ASSERT_EQ_INT(0, static_cast<int>(devices().count(1700000000)));
  TEST_ASSERT_TRUE(access((test_dir + "/devices.json").c_str(), F_OK) != 0);
  return 0;
}

int test_persistence_failure() {
  reset_table();
  devices().set_path_for_tests("/dev/null/devices.json");
  std::string token, id;
  TEST_ASSERT_TRUE(!devices().pair("Browser", "10.0.0.1", 1700000000, &token,
                                   &id));
  TEST_ASSERT_TRUE(token.empty());
  TEST_ASSERT_EQ_INT(0, static_cast<int>(devices().count(1700000000)));
  reset_table();
  return 0;
}

int test_routes() {
  reset_table();
  TEST_ASSERT_TRUE(add_routes());

  const char *agent =
      "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
      "(KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";

  Request req = device_request("/api/v1/device", agent);
  Response res;
  req.approved = false;
  TEST_ASSERT_TRUE(call(Method::Post, "/api/v1/device", req, res));
  TEST_ASSERT_EQ_INT(403, res.status);
  TEST_ASSERT_TRUE(res.body.find("approval_required") != std::string::npos);

  req = device_request("/api/v1/device", agent);
  req.approved = true;
  res = Response{};
  TEST_ASSERT_TRUE(call(Method::Post, "/api/v1/device", req, res));
  TEST_ASSERT_EQ_INT(200, res.status);
  const std::string token = cookie_token(res);
  TEST_ASSERT_EQ_INT(64, static_cast<int>(token.size()));
  const cJSON *data = body_data(res);
  const std::string id = onion_cjson::string_item(data, "id", "");
  TEST_ASSERT_EQ_INT(16, static_cast<int>(id.size()));
  TEST_ASSERT_STREQ("Chrome on Windows",
                    onion_cjson::string_item(data, "label", ""));

  req = device_request("/api/v1/devices", agent);
  req.device_trusted = true;
  req.device_id = id;
  res = Response{};
  TEST_ASSERT_TRUE(call(Method::Get, "/api/v1/devices", req, res));
  TEST_ASSERT_EQ_INT(200, res.status);
  TEST_ASSERT_TRUE(res.body.find(token) == std::string::npos);
  TEST_ASSERT_TRUE(res.body.find("hash") == std::string::npos);
  TEST_ASSERT_TRUE(res.body.find("salt") == std::string::npos);
  data = body_data(res);
  const cJSON *items = onion_cjson::item(data, "items");
  TEST_ASSERT_TRUE(cJSON_IsArray(items));
  TEST_ASSERT_EQ_INT(1, cJSON_GetArraySize(items));
  const cJSON *item = cJSON_GetArrayItem(items, 0);
  TEST_ASSERT_STREQ(id.c_str(), onion_cjson::string_item(item, "id", ""));
  TEST_ASSERT_TRUE(onion_cjson::bool_item(item, "current"));

  req = device_request("/api/v1/devices/deadbeefdeadbeef", agent);
  req.params["id"] = "deadbeefdeadbeef";
  res = Response{};
  TEST_ASSERT_TRUE(call(Method::Delete, "/api/v1/devices/deadbeefdeadbeef",
                        req, res));
  TEST_ASSERT_EQ_INT(404, res.status);

  req = device_request("/api/v1/devices/" + id, agent);
  req.params["id"] = id;
  res = Response{};
  TEST_ASSERT_TRUE(call(Method::Delete, "/api/v1/devices/" + id, req, res));
  TEST_ASSERT_EQ_INT(200, res.status);

  req = device_request("/api/v1/device", agent);
  req.approved = true;
  res = Response{};
  TEST_ASSERT_TRUE(call(Method::Post, "/api/v1/device", req, res));
  const std::string second = cookie_token(res);
  data = body_data(res);
  const std::string second_id = onion_cjson::string_item(data, "id", "");
  req = device_request("/api/v1/device", agent);
  req.device_trusted = true;
  req.device_id = second_id;
  res = Response{};
  TEST_ASSERT_TRUE(call(Method::Delete, "/api/v1/device", req, res));
  TEST_ASSERT_EQ_INT(200, res.status);
  TEST_ASSERT_TRUE(cookie_token(res).empty());
  TEST_ASSERT_TRUE(res.body.find("\"revoked\":true") != std::string::npos);
  TEST_ASSERT_TRUE(!devices().lookup(second, 1700000000, nullptr));

  req = device_request("/api/v1/devices", agent);
  res = Response{};
  TEST_ASSERT_TRUE(call(Method::Delete, "/api/v1/devices", req, res));
  TEST_ASSERT_EQ_INT(200, res.status);
  TEST_ASSERT_EQ_INT(0, cJSON_GetArraySize(onion_cjson::item(
                            body_data(res), "items")));
  return 0;
}

int test_session_fields() {
  reset_table();
  sessions().set_pin("");
  devices().set_default_days(0);
  std::string token, id;
  TEST_ASSERT_TRUE(devices().pair("Firefox on Linux", "192.168.0.7",
                                  1700000000, &token, &id));

  Request req;
  req.device_trusted = true;
  req.device_id = id;
  req.headers["cookie"] = "akd=" + token;
  Response res;
  session_info(req, res);
  TEST_ASSERT_EQ_INT(200, res.status);
  onion_cjson::Root root(res.body);
  const cJSON *data = onion_cjson::item(root.get(), "data");
  TEST_ASSERT_TRUE(onion_cjson::bool_item(data, "device"));
  TEST_ASSERT_EQ_INT(0, onion_cjson::int_item(data, "device_expires_in", -1));
  TEST_ASSERT_STREQ("Firefox on Linux",
                    onion_cjson::string_item(data, "device_label", ""));

  bool reissued = false;
  for (const auto &header : res.headers)
    if (header.first == "Set-Cookie" && header.second.rfind("akd=", 0) == 0 &&
        header.second.find("Max-Age=34560000") != std::string::npos)
      reissued = true;
  TEST_ASSERT_TRUE(reissued);
  return 0;
}

int test_dangerous_needs_approval() {
  Request req;
  req.device_trusted = true;
  req.device_id = "0123456789abcdef";
  req.headers["x-ak"] = "1";
  const char *code = "";
  TEST_ASSERT_EQ_INT(403, check_guards(req, Dangerous, false, &code));
  TEST_ASSERT_STREQ("approval_required", code);
  req.approved = true;
  TEST_ASSERT_EQ_INT(0, check_guards(req, Dangerous, false, &code));
  return 0;
}

int test_startup_pin_keeps_devices() {
  reset_table();
  const long long now = 1700000000;
  std::string token, id;
  TEST_ASSERT_TRUE(
      devices().pair("Browser", "192.168.0.7", now, &token, &id));
  sessions().set_pin("1234");
  DeviceTable::Device device;
  TEST_ASSERT_TRUE(devices().lookup(token, now + 10, &device));
  sessions().set_pin("");
  return 0;
}

} // namespace

extern "C" int test_connect_devices_suite(void) {
  make_test_dir();
  if (test_dir.empty())
    return onion_test_fail(__FILE__, __LINE__, "no temporary directory");
  reset_table();
  int failures = 0;
  failures += onion_test_run("connect_devices.pair_lookup", test_pair_and_lookup);
  failures += onion_test_run("connect_devices.prune_limit", test_prune_and_limit);
  failures += onion_test_run("connect_devices.revoke_pin", test_revoke_and_pin);
  failures += onion_test_run("connect_devices.persistence_failure",
                             test_persistence_failure);
  failures += onion_test_run("connect_devices.routes", test_routes);
  failures += onion_test_run("connect_devices.session_fields", test_session_fields);
  failures += onion_test_run("connect_devices.startup_pin", test_startup_pin_keeps_devices);
  failures += onion_test_run("connect_devices.dangerous",
                             test_dangerous_needs_approval);
  remove_test_dir();
  return failures;
}
