/* /api/v1/logs: the HEN's own logs only (a fixed name table, never a path
   from the web), scrubbed of console identifiers and addresses like
   reports are (onion/report.h). */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/payload_rules.hpp"

#include <onion/distribution.h>
#include <onion/report.h>

#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace web::api {
namespace {

constexpr long kDefaultTail = 64 * 1024;
constexpr long kMaxTail = 256 * 1024;

const struct {
  const char *name, *path;
} kLogs[] = {{"hen", ONION_DIST_LOG_PATH},
             {"crash", ONION_DIST_CRASH_LOG_PATH},
             {"util", ONION_DIST_UTIL_LOG_PATH},
             {"util_crash", ONION_DIST_UTIL_CRASH_LOG_PATH},
             {"shellui", ONION_DIST_SHELLUI_LOG_PATH}};

void list_logs(Request &, Response &res) {
  cJSON *data = cJSON_CreateArray();
  for (const auto &log : kLogs) {
    struct stat st {};
    if (stat(log.path, &st) != 0 || !S_ISREG(st.st_mode))
      continue;
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "name", log.name);
    cJSON_AddNumberToObject(item, "size", static_cast<double>(st.st_size));
    cJSON_AddNumberToObject(item, "modified", static_cast<double>(st.st_mtime));
    cJSON_AddItemToArray(data, item);
  }
  ok(res, data);
}

void get_log(Request &req, Response &res) {
  const auto name = req.params.find("name");
  const char *path = nullptr;
  for (const auto &log : kLogs)
    if (name != req.params.end() && name->second == log.name)
      path = log.path;
  if (!path) {
    fail(res, 404, "not_found", "No such log.");
    return;
  }
  long tail = kDefaultTail;
  if (const auto q = req.query.find("tail"); q != req.query.end()) {
    char *end = nullptr;
    tail = std::strtol(q->second.c_str(), &end, 10);
    if (q->second.empty() || !end || *end || tail < 1 || tail > kMaxTail) {
      fail(res, 400, "invalid_tail", "tail is 1 to 262144 bytes.");
      return;
    }
  }
  const int fd = open(path, O_RDONLY);
  struct stat st {};
  if (fd < 0 || fstat(fd, &st) != 0) {
    if (fd >= 0)
      close(fd);
    fail(res, 404, "not_found", "This log does not exist yet.");
    return;
  }
  const uint64_t size = static_cast<uint64_t>(st.st_size);
  const uint64_t from = payload_rules::tail_offset(size, static_cast<uint64_t>(tail));
  std::string raw(size - from, '\0');
  const ssize_t got = pread(fd, raw.data(), raw.size(), static_cast<off_t>(from));
  close(fd);
  raw.resize(got > 0 ? static_cast<size_t>(got) : 0);
  if (from > 0) { /* start on a whole line */
    const size_t nl = raw.find('\n');
    raw.erase(0, nl == std::string::npos ? 0 : nl + 1);
  }
  std::string text(raw.size() * 2 + 256, '\0');
  text.resize(onion_report_sanitize(raw.data(), raw.size(), text.data(), text.size(),
                                    nullptr));
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", name->second.c_str());
  cJSON_AddNumberToObject(data, "size", static_cast<double>(size));
  cJSON_AddBoolToObject(data, "truncated", from > 0);
  cJSON_AddStringToObject(data, "text", text.c_str());
  ok(res, data);
}

} // namespace

void register_logs() {
  route(Method::Get, "/api/v1/logs", Authed, list_logs);
  route(Method::Get, "/api/v1/logs/{name}", Authed, get_log);
}

} // namespace web::api
