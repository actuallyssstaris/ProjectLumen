#include "lumen_tools/dev_tools.hpp"

#include "freebsd-helper.h"
#include "onion_cjson.hpp"

#include <onion/distribution.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <sys/sysctl.h>
#include <vector>

namespace lumen::dev_tools {
namespace {

struct Proc {
  int pid;
  std::string name;
  long rss_kb;
};

const char *log_path(const std::string &which) {
  if (which == "util")
    return ONION_DIST_UTIL_LOG_PATH;
  if (which == "shellui")
    return ONION_DIST_SHELLUI_LOG_PATH;
  if (which == "crash")
    return ONION_DIST_CRASH_LOG_PATH;
  return ONION_DIST_LOG_PATH;
}

} // namespace

std::string processes_json() {
  std::vector<Proc> procs;
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
  size_t size = 0;
  if (sysctl(mib, 4, nullptr, &size, nullptr, 0) == 0 && size > 0) {
    size += size / 4;
    std::vector<char> buf(size);
    if (sysctl(mib, 4, buf.data(), &size, nullptr, 0) == 0) {
      for (char *p = buf.data(); p < buf.data() + size;) {
        auto *ki = reinterpret_cast<struct kinfo_proc *>(p);
        if (ki->ki_structsize <= 0)
          break;
        p += ki->ki_structsize;
        procs.push_back({ki->ki_pid, ki->ki_comm,
                         static_cast<long>(ki->ki_rssize) * 16});
      }
    }
  }
  std::sort(procs.begin(), procs.end(),
            [](const Proc &a, const Proc &b) { return a.rss_kb > b.rss_kb; });

  cJSON *root = cJSON_CreateObject();
  cJSON *list = cJSON_AddArrayToObject(root, "procs");
  for (const Proc &proc : procs) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddNumberToObject(item, "pid", proc.pid);
    cJSON_AddStringToObject(item, "name", proc.name.c_str());
    cJSON_AddNumberToObject(item, "rss_kb", static_cast<double>(proc.rss_kb));
    cJSON_AddItemToArray(list, item);
  }
  return onion_cjson::print_owned(root);
}

std::string log_tail_json(const std::string &which, int lines) {
  lines = std::clamp(lines, 1, 200);
  const char *path = log_path(which);
  std::deque<std::string> tail;
  if (FILE *file = std::fopen(path, "rb")) {
    /* Only the last 64 KB matter for a short tail. */
    if (std::fseek(file, 0, SEEK_END) == 0) {
      const long end = std::ftell(file);
      std::fseek(file, end > 65536 ? end - 65536 : 0, SEEK_SET);
    }
    char line[512];
    while (std::fgets(line, sizeof(line), file)) {
      std::string text(line);
      while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.pop_back();
      tail.push_back(std::move(text));
      if (static_cast<int>(tail.size()) > lines)
        tail.pop_front();
    }
    std::fclose(file);
  }
  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "path", path);
  cJSON *list = cJSON_AddArrayToObject(root, "lines");
  for (const std::string &text : tail)
    cJSON_AddItemToArray(list, cJSON_CreateString(text.c_str()));
  return onion_cjson::print_owned(root);
}

} // namespace lumen::dev_tools

#include "../connect/api/api_common.hpp"
#include "remote_apps.hpp"

#include <dirent.h>
#include <set>

namespace lumen::dev_tools {

std::string library_json() {
  std::set<std::string> ids;
  for (const char *root : {"/user/app", "/user/appmeta/external"}) {
    DIR *dir = opendir(root);
    if (!dir)
      continue;
    while (const dirent *entry = readdir(dir)) {
      const std::string name = entry->d_name;
      if (name.size() == 9 && std::isupper(static_cast<unsigned char>(name[0])))
        ids.insert(name);
    }
    closedir(dir);
  }
  struct App {
    std::string id;
    remote_apps::Meta meta;
  };
  std::vector<App> apps;
  for (const std::string &id : ids) {
    App app{id, {}};
    if (web::api::title_meta(id, &app.meta))
      apps.push_back(std::move(app));
  }
  std::sort(apps.begin(), apps.end(), [](const App &a, const App &b) {
    return a.meta.title < b.meta.title;
  });
  cJSON *root = cJSON_CreateObject();
  cJSON *list = cJSON_AddArrayToObject(root, "apps");
  for (const App &app : apps) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", app.id.c_str());
    cJSON_AddStringToObject(item, "title", app.meta.title.c_str());
    cJSON_AddStringToObject(item, "version", app.meta.version.c_str());
    cJSON_AddStringToObject(item, "platform", app.meta.platform.c_str());
    cJSON_AddItemToArray(list, item);
  }
  return onion_cjson::print_owned(root);
}

} // namespace lumen::dev_tools
