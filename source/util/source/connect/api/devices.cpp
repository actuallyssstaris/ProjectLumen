#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/server_internal.hpp"

#include <ctime>
#include <string>

namespace web::api {
namespace {

constexpr size_t kMaxLabel = 40;

bool contains(const std::string &text, const char *needle) {
  return text.find(needle) != std::string::npos;
}

std::string readable_text(const std::string &value) {
  std::string out;
  out.reserve(value.size());
  for (char c : value) {
    const unsigned char byte = static_cast<unsigned char>(c);
    if (byte >= 0x20 && byte != 0x7f)
      out.push_back(c);
  }
  const size_t first = out.find_first_not_of(' ');
  if (first == std::string::npos) {
    out.clear();
    return out;
  }
  const size_t last = out.find_last_not_of(' ');
  return out.substr(first, last - first + 1);
}

std::string label_text(const std::string &value) {
  std::string out = readable_text(value);
  if (out.size() > kMaxLabel)
    out.resize(kMaxLabel);
  return out;
}

std::string browser_name(const std::string &agent) {
  if (contains(agent, "Edg/") || contains(agent, "EdgiOS/") ||
      contains(agent, "EdgA/"))
    return "Edge";
  if (contains(agent, "OPR/") || contains(agent, "Opera"))
    return "Opera";
  if (contains(agent, "SamsungBrowser/"))
    return "Samsung Internet";
  if (contains(agent, "FxiOS/") || contains(agent, "Firefox/"))
    return "Firefox";
  if (contains(agent, "CriOS/") || contains(agent, "Chrome/"))
    return "Chrome";
  if (contains(agent, "Safari/") && contains(agent, "Version/"))
    return "Safari";
  return "Browser";
}

std::string system_name(const std::string &agent) {
  if (contains(agent, "Windows"))
    return "Windows";
  if (contains(agent, "Android"))
    return "Android";
  if (contains(agent, "iPhone") || contains(agent, "iPad") ||
      contains(agent, "iPod"))
    return "iOS";
  if (contains(agent, "CrOS"))
    return "ChromeOS";
  if (contains(agent, "Mac OS X") || contains(agent, "Macintosh"))
    return "macOS";
  if (contains(agent, "Linux"))
    return "Linux";
  return {};
}

std::string request_label(const Request &req) {
  const auto it = req.headers.find("user-agent");
  if (it == req.headers.end())
    return "Browser";
  const std::string agent = readable_text(it->second);
  const std::string browser = browser_name(agent);
  const std::string system = system_name(agent);
  if (browser == "Browser" || system.empty())
    return label_text(browser);
  return label_text(browser + " on " + system);
}

long long expires_in(long long expires, long long now) {
  return expires == 0 ? 0 : (expires > now ? expires - now : 0);
}

long long cookie_age(long long expires, long long now) {
  if (expires == 0)
    return kDeviceNeverCookieSec;
  const long long left = expires - now;
  return left > 0 ? left : 1;
}

void post_device(Request &req, Response &res) {
  if (!req.approved) {
    fail(res, 403, "approval_required", "Approve this device on your PS5 first.");
    return;
  }
  const long long now = static_cast<long long>(time(nullptr));
  const std::string label = request_label(req);
  std::string token, id;
  long long expires = 0;
  if (!devices().pair(label, req.client_ip, now, &token, &id, &expires)) {
    fail(res, 500, "io", "The paired device could not be saved.");
    return;
  }
  if (req.device_trusted && !req.device_id.empty() && req.device_id != id)
    devices().revoke(req.device_id);
  set_device_cookie(res, token, cookie_age(expires, now));
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "id", id.c_str());
  cJSON_AddStringToObject(data, "label", label.c_str());
  cJSON_AddNumberToObject(data, "expires_in",
                          static_cast<double>(expires_in(expires, now)));
  ok(res, data);
}

void get_devices(Request &req, Response &res) {
  const long long now = static_cast<long long>(time(nullptr));
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const DeviceTable::Device &device : devices().list(now)) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", device.id.c_str());
    cJSON_AddStringToObject(item, "label", device.label.c_str());
    cJSON_AddStringToObject(item, "ip", device.ip.c_str());
    cJSON_AddNumberToObject(item, "created",
                            static_cast<double>(device.created));
    cJSON_AddNumberToObject(item, "expires_in",
                            static_cast<double>(expires_in(device.expires, now)));
    cJSON_AddBoolToObject(item, "current", device.id == req.device_id);
    cJSON_AddBoolToObject(item, "online",
                          device.last_seen > 0 &&
                              now - device.last_seen <= DeviceTable::kOnlineSec);
    cJSON_AddItemToArray(items, item);
  }
  cJSON_AddNumberToObject(data, "online_count",
                          static_cast<double>(devices().online_count(now)));
  ok(res, data);
}

void delete_device(Request &req, Response &res) {
  std::string id;
  if (!text_param(req, res, "id", &id, 64))
    return;
  bool write_failed = false;
  if (!devices().revoke(id, &write_failed)) {
    if (write_failed)
      fail(res, 500, "io", "The paired device could not be saved.");
    else
      fail(res, 404, "not_found", "There is no such paired device.");
    return;
  }
  const bool current = id == req.device_id;
  if (current)
    clear_device_cookie(res);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "id", id.c_str());
  cJSON_AddBoolToObject(data, "current", current);
  ok(res, data);
}

void delete_devices(Request &, Response &res) {
  devices().revoke_all();
  clear_device_cookie(res);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "revoked", true);
  ok(res, data);
}

void delete_current_device(Request &req, Response &res) {
  bool write_failed = false;
  const bool removed = !req.device_id.empty() && devices().revoke(req.device_id, &write_failed);
  clear_device_cookie(res);
  if (write_failed) {
    fail(res, 500, "io", "The paired device could not be saved.");
    return;
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "revoked", removed);
  ok(res, data);
}

} // namespace

void register_devices() {
  route(Method::Post, "/api/v1/device", Authed | Mutating, post_device);
  route(Method::Get, "/api/v1/devices", Authed, get_devices);
  route(Method::Delete, "/api/v1/devices/{id}", Authed | Mutating, delete_device);
  route(Method::Delete, "/api/v1/devices", Authed | Mutating, delete_devices);
  route(Method::Delete, "/api/v1/device", Authed | Mutating,
        delete_current_device);
}

} // namespace web::api
