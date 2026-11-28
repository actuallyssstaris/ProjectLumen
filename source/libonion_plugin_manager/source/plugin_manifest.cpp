#include <onion/plugin_manifest.hpp>

#include <cJSON.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace onion::plugin {
namespace {

constexpr const char *kPermissions[] = {
    "fs.own",      "fs.read",   "fs.write",   "fs.usb",     "net.client",
    "net.listen",  "proc.list", "proc.memory", "game.inject", "sys.sensors",
    "sys.fan",     "sys.notify", "sys.launch", "ui.menu",    "ui.overlay",
    "kernel",
};

bool read_int(std::string_view &text, int *out) {
  if (text.empty() || text[0] < '0' || text[0] > '9') return false;
  int value = 0;
  while (!text.empty() && text[0] >= '0' && text[0] <= '9') {
    value = value * 10 + (text[0] - '0');
    if (value > 99999) return false;
    text.remove_prefix(1);
  }
  *out = value;
  return true;
}

/* Missing parts count as 0. parts tells how many were given. */
bool parse_loose(std::string_view text, Version *out, int *parts) {
  int *fields[] = {&out->major, &out->minor, &out->patch};
  *out = {};
  *parts = 0;
  for (int i = 0; i < 3; ++i) {
    if (text.empty() && i > 0) break;
    if (text == "x" || text == "*") break;
    if (!read_int(text, fields[i])) return false;
    ++*parts;
    if (text.empty()) break;
    if (text[0] == '-' || text[0] == '+') { text = {}; break; }
    if (text[0] != '.' || i == 2) return false;
    text.remove_prefix(1);
  }
  return text.empty();
}

bool check_one(const Version &v, std::string_view term) {
  if (term == "*" || term.empty()) return true;
  std::string_view op;
  for (const char *candidate : {">=", "<=", ">", "<", "=", "^", "~"}) {
    if (term.starts_with(candidate)) {
      op = candidate;
      term.remove_prefix(op.size());
      break;
    }
  }
  Version want;
  int parts = 0;
  if (!parse_loose(term, &want, &parts)) return false;
  if (op == ">=") return v >= want;
  if (op == "<=") return v <= want;
  if (op == ">") return v > want;
  if (op == "<") return v < want;
  Version upper = want;
  if (op == "^") {
    if (want.major > 0 || parts == 1) upper = {want.major + 1, 0, 0};
    else if (want.minor > 0 || parts == 2) upper = {0, want.minor + 1, 0};
    else upper = {0, 0, want.patch + 1};
    return v >= want && v < upper;
  }
  /* "~1.2" and plain "1.2" both mean 1.2.x */
  if (op == "~" || parts < 3) {
    upper = parts == 1 ? Version{want.major + 1, 0, 0}
                       : Version{want.major, want.minor + 1, 0};
    return v >= want && v < upper;
  }
  return v == want;
}

uint32_t firmware_code(const char *text) {
  int major = 0, minor = 0;
  if (!text || std::sscanf(text, "%d.%d", &major, &minor) != 2 || major < 0 ||
      major > 99 || minor < 0 || minor > 99)
    return 0;
  /* 13.60 is 0x13600000 */
  return static_cast<uint32_t>(((major / 10) << 28) | ((major % 10) << 24) |
                               ((minor / 10) << 20) | ((minor % 10) << 16));
}

bool valid_id(std::string_view id) {
  if (id.empty() || id.size() >= 32) return false;
  for (char c : id)
    if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
        !(c >= '0' && c <= '9') && c != '-' &&
        c != '_' && c != '.')
      return false;
  return true;
}

} // namespace

bool parse_version(std::string_view text, Version *out) {
  int parts = 0;
  return parse_loose(text, out, &parts) && parts == 3;
}

bool version_satisfies(std::string_view version, std::string_view range) {
  Version v;
  if (!parse_version(version, &v)) return false;
  while (!range.empty()) {
    while (!range.empty() && range[0] == ' ') range.remove_prefix(1);
    const size_t end = range.find(' ');
    const std::string_view term = range.substr(0, end);
    if (!term.empty() && !check_one(v, term)) return false;
    range = end == std::string_view::npos ? std::string_view{}
                                          : range.substr(end + 1);
  }
  return true;
}

bool known_permission(std::string_view name) {
  for (const char *known : kPermissions)
    if (name == known) return true;
  return false;
}

bool firmware_in_range(const Manifest &manifest, uint32_t firmware) {
  const uint32_t fw = firmware & 0xffff0000u;
  if (!fw) return true;
  if (manifest.fw_min && fw < manifest.fw_min) return false;
  if (manifest.fw_max && fw > manifest.fw_max) return false;
  return true;
}

std::string parse_manifest(std::string_view json, Manifest *out) {
  *out = {};
  cJSON *root = cJSON_ParseWithLength(json.data(), json.size());
  if (!cJSON_IsObject(root)) {
    cJSON_Delete(root);
    return "manifest is not valid JSON";
  }
  std::string error;
  const cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
  const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
  Version parsed;
  if (!cJSON_IsString(id) || !valid_id(id->valuestring))
    error = "bad id";
  else if (!cJSON_IsString(version) ||
           !parse_version(version->valuestring, &parsed))
    error = "bad version";
  else {
    out->id = id->valuestring;
    out->version = version->valuestring;
  }

  const cJSON *item = nullptr;
  const cJSON *requires_ = cJSON_GetObjectItemCaseSensitive(root, "requires");
  if (error.empty() && requires_) {
    if (!cJSON_IsObject(requires_)) error = "requires must be an object";
    cJSON_ArrayForEach(item, requires_) {
      if (!error.empty()) break;
      if (!cJSON_IsString(item) || !valid_id(item->string))
        error = "bad requires entry";
      else
        out->requires_[item->string] = item->valuestring;
    }
  }

  const cJSON *perms = cJSON_GetObjectItemCaseSensitive(root, "permissions");
  if (error.empty() && perms) {
    if (!cJSON_IsArray(perms)) error = "permissions must be a list";
    cJSON_ArrayForEach(item, perms) {
      if (!error.empty()) break;
      if (!cJSON_IsString(item) || !known_permission(item->valuestring))
        error = std::string("unknown permission ") +
                (cJSON_IsString(item) ? item->valuestring : "?");
      else
        out->permissions.push_back(item->valuestring);
    }
  }

  const cJSON *fw = cJSON_GetObjectItemCaseSensitive(root, "firmware");
  if (error.empty() && fw) {
    const cJSON *min = cJSON_GetObjectItemCaseSensitive(fw, "min");
    const cJSON *max = cJSON_GetObjectItemCaseSensitive(fw, "max");
    if (min) out->fw_min = firmware_code(cJSON_GetStringValue(min));
    if (max) out->fw_max = firmware_code(cJSON_GetStringValue(max));
    if ((min && !out->fw_min) || (max && !out->fw_max))
      error = "bad firmware range";
  }
  cJSON_Delete(root);
  if (!error.empty()) *out = {};
  return error;
}

} // namespace onion::plugin
