#include "lumen_tools/plugin_store.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "onion_cjson.hpp"
#include "payload_center/payload_center_store.hpp"

#include <onion/log.h>
#include <onion/platform.h>

#include <openssl/evp.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace lumen::plugin_store {
namespace {

using onion::cheats::sync::HttpRequest;
using onion::cheats::sync::Ps5HttpTransport;
using onion::cheats::sync::SyncStatus;

struct Item {
  const char *id, *name, *author, *license;
  const char *release; /* latest release, GitHub or Gitea API */
  const char *asset;   /* exact asset name, or a suffix starting with '.' */
  const char *file;    /* saved as */
  const char *title;   /* game plugins: the game's title id */
  const char *game;    /* the game's name */
};

/* Only what Lumen does not already do itself. */
constexpr Item kItems[] = {
    {"orbiskate", "OrbiSkate", "interverti", "GPL-3.0",
     "https://git.lbxmb.fr/api/v1/repos/interverti/orbiskate/releases/latest",
     "orbiskate.prx", "orbiskate.prx", "CUSA37423", "skate."},
    {"turbo5", "4Turbo5", "juncd2", "MIT",
     "https://api.github.com/repos/juncd2/4Turbo5/releases/latest",
     "DMC5_turbo.prx", "DMC5_turbo.prx", "CUSA08216", "Devil May Cry 5"},
    {"infinity_base", "Infinity Base", "Kwarz-git", "MIT",
     "https://api.github.com/repos/Kwarz-git/infinity-base-ps4/releases/latest",
     "infinity_base_en.prx", "infinity_base_en.prx", "CUSA01705", "Disney Infinity 3.0"},
};

constexpr const char *kGameRoot = "/data/lumen/pluginloader";
constexpr const char *kVersionDir = "/data/lumen/plugin_store";
constexpr size_t kMaxFile = 64 * 1024 * 1024;

struct State {
  std::string state = "idle", error;
};
std::mutex s_mutex;
State s_state[sizeof(kItems) / sizeof(kItems[0])];
std::atomic<bool> s_running{false};

const Item *find(const std::string &id, size_t *index) {
  for (size_t i = 0; i < sizeof(kItems) / sizeof(kItems[0]); ++i)
    if (id == kItems[i].id) {
      *index = i;
      return &kItems[i];
    }
  return nullptr;
}

std::string path_of(const Item &item) {
  if (item.title)
    return std::string(kGameRoot) + "/" + item.title + "/" + item.file;
  return std::string(onion::payload_center::kPayloadDir) + "/" + item.file;
}

std::string version_path(const Item &item) {
  return std::string(kVersionDir) + "/" + item.id;
}

bool fetch(const std::string &url, size_t limit, FILE *file, std::string *text) {
  HttpRequest request;
  request.url = url.c_str();
  request.timeout_ms = 180000;
  request.max_body_bytes = limit;
  request.user_agent = "Lumen";
  Ps5HttpTransport http;
  return http.perform(request, [&](const void *data, size_t size) {
           if (file)
             return std::fwrite(data, 1, size, file) == size ? SyncStatus::Ok
                                                             : SyncStatus::Io;
           text->append(static_cast<const char *>(data), size);
           return SyncStatus::Ok;
         }) == SyncStatus::Ok;
}

bool matches(const char *want, const std::string &name) {
  if (want[0] != '.')
    return name == want;
  const size_t n = std::strlen(want);
  return name.size() > n && name.compare(name.size() - n, n, want) == 0;
}

std::string file_sha256(const std::string &path) {
  FILE *f = std::fopen(path.c_str(), "rb");
  if (!f)
    return {};
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
  char buf[16384];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
    EVP_DigestUpdate(ctx, buf, n);
  std::fclose(f);
  unsigned char digest[EVP_MAX_MD_SIZE];
  unsigned int length = 0;
  EVP_DigestFinal_ex(ctx, digest, &length);
  EVP_MD_CTX_free(ctx);
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  for (unsigned int i = 0; i < length; ++i) {
    out.push_back(kHex[digest[i] >> 4]);
    out.push_back(kHex[digest[i] & 15]);
  }
  return out;
}

void set_state(size_t index, const char *state, const std::string &error) {
  std::lock_guard<std::mutex> lock(s_mutex);
  s_state[index].state = state;
  s_state[index].error = error;
}

std::string read_version(const Item &item) {
  char buf[64] = {};
  if (FILE *f = std::fopen(version_path(item).c_str(), "r")) {
    if (!std::fgets(buf, sizeof(buf), f))
      buf[0] = 0;
    std::fclose(f);
  }
  return buf;
}

std::string install(const Item &item) {
  std::string release;
  if (!fetch(item.release, 512 * 1024, nullptr, &release))
    return "network";
  onion_cjson::Root parsed(release);
  if (!parsed)
    return "network";
  const std::string version = onion_cjson::string_item(parsed.get(), "tag_name", "");
  std::string url, digest;
  const cJSON *asset = nullptr;
  cJSON_ArrayForEach(asset, cJSON_GetObjectItemCaseSensitive(parsed.get(), "assets")) {
    if (!matches(item.asset, onion_cjson::string_item(asset, "name", "")))
      continue;
    url = onion_cjson::string_item(asset, "browser_download_url", "");
    digest = onion_cjson::string_item(asset, "digest", ""); /* GitHub: "sha256:<hex>" */
    break;
  }
  if (url.empty())
    return "missing";

  const std::string path = path_of(item);
  mkdir("/data/lumen", 0777);
  mkdir(kVersionDir, 0777);
  if (item.title) {
    mkdir(kGameRoot, 0777);
    mkdir((std::string(kGameRoot) + "/" + item.title).c_str(), 0777);
  } else {
    mkdir(onion::payload_center::kPayloadDir, 0777);
  }
  const std::string temp = path + ".part";
  FILE *out = std::fopen(temp.c_str(), "wb");
  const bool ok = out && fetch(url, kMaxFile, out, nullptr);
  if (out)
    std::fclose(out);
  if (!ok) {
    unlink(temp.c_str());
    return "network";
  }
  if (digest.rfind("sha256:", 0) == 0 && file_sha256(temp) != digest.substr(7)) {
    unlink(temp.c_str());
    return "hash";
  }
  if (rename(temp.c_str(), path.c_str()) != 0) {
    unlink(temp.c_str());
    return "write";
  }
  if (FILE *f = std::fopen(version_path(item).c_str(), "w")) {
    std::fputs(version.c_str(), f);
    std::fclose(f);
  }
  return {};
}

struct Job {
  size_t index;
};

void *worker(void *arg) {
  const size_t index = static_cast<Job *>(arg)->index;
  delete static_cast<Job *>(arg);
  const Item &item = kItems[index];
  const std::string error = install(item);
  set_state(index, error.empty() ? "ok" : "error", error);
  LOG_INFO("plugin store: %s %s", item.id, error.empty() ? "installed" : error.c_str());
  onion_notify(true, error.empty() ? "notify.store.plugin_ready" : "notify.store.plugin_failed",
               item.name);
  s_running.store(false);
  return nullptr;
}

} // namespace

std::string list_json() {
  cJSON *items = cJSON_CreateArray();
  for (size_t i = 0; i < sizeof(kItems) / sizeof(kItems[0]); ++i) {
    const Item &item = kItems[i];
    State state;
    {
      std::lock_guard<std::mutex> lock(s_mutex);
      state = s_state[i];
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", item.id);
    cJSON_AddStringToObject(o, "name", item.name);
    cJSON_AddStringToObject(o, "author", item.author);
    cJSON_AddStringToObject(o, "license", item.license);
    cJSON_AddStringToObject(o, "kind", item.title ? "game" : "plugin");
    cJSON_AddStringToObject(o, "title", item.title ? item.title : "");
    cJSON_AddStringToObject(o, "game", item.game ? item.game : "");
    cJSON_AddBoolToObject(o, "installed", access(path_of(item).c_str(), F_OK) == 0);
    cJSON_AddStringToObject(o, "version", read_version(item).c_str());
    cJSON_AddStringToObject(o, "state", state.state.c_str());
    cJSON_AddStringToObject(o, "error", state.error.c_str());
    cJSON_AddItemToArray(items, o);
  }
  cJSON *out = cJSON_CreateObject();
  cJSON_AddItemToObject(out, "items", items);
  return onion_cjson::print_owned(out);
}

bool get(const std::string &id) {
  size_t index = 0;
  if (!find(id, &index) || s_running.exchange(true))
    return false;
  set_state(index, "running", "");
  pthread_t thread{};
  auto *job = new Job{index};
  if (pthread_create(&thread, nullptr, worker, job) != 0) {
    delete job;
    set_state(index, "error", "thread");
    s_running.store(false);
    return false;
  }
  pthread_detach(thread);
  return true;
}

bool remove(const std::string &id) {
  size_t index = 0;
  const Item *item = find(id, &index);
  if (!item)
    return false;
  unlink(version_path(*item).c_str());
  set_state(index, "idle", "");
  return unlink(path_of(*item).c_str()) == 0;
}

} // namespace lumen::plugin_store
