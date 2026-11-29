#include "lumen_tools/app_store.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "onion_cjson.hpp"

#include <onion/log.h>

#include <miniz.h>
#include <openssl/evp.h>

#include <atomic>
#include <ctime>
#include <cstdio>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace lumen::app_store {
namespace {

using onion::cheats::sync::HttpRequest;
using onion::cheats::sync::Ps5HttpTransport;
using onion::cheats::sync::SyncStatus;

constexpr const char *kApi = "https://prosperostore.net/api/v1";
constexpr const char *kAppsRoot = "/data/homebrew";
constexpr const char *kTemp = "/data/lumen/tmp";
constexpr size_t kMaxIndex = 4 * 1024 * 1024;
/* Keeps the reply to ShellUI small. */
constexpr int kMaxListed = 60;
constexpr size_t kMaxApp = 2ull * 1024 * 1024 * 1024;

/* Picked from ProsperoStore's most downloaded apps. Shown first. */
const char *const kFeatured[] = {
    "PPSA99000", "PPSA99203", "PPSA99169", "PPSA50011", "PPSA98260",
    "PPSA99764", "PPSA98510", "PPSA99810", "PPSA90210", "PPSA99003",
    "PPSA99360", "PPSA97358", "PPSA85300", "PPSA99594", "PPSA99109",
    "PPSA99180", "PPSA99247", "PPSA99002", "PPSA99131", "PPSA99505",
    "PPSA99922",
};

struct State {
  std::string state = "idle", id, error;
  int progress = -1;
};

std::mutex s_mutex;
State s_state;
std::atomic<bool> s_running{false};

void set_state(const std::string &state, int progress,
               const std::string &error = {}) {
  std::lock_guard<std::mutex> lock(s_mutex);
  s_state.state = state;
  s_state.progress = progress;
  s_state.error = error;
}

bool fetch_text(const std::string &url, size_t max, std::string *out) {
  HttpRequest request;
  request.url = url.c_str();
  request.timeout_ms = 30000;
  request.max_body_bytes = max;
  Ps5HttpTransport http;
  out->clear();
  return http.perform(request, [&](const void *data, size_t size) {
           out->append(static_cast<const char *>(data), size);
           return SyncStatus::Ok;
         }) == SyncStatus::Ok;
}


std::string str(const cJSON *object, const char *key, const char *fallback) {
  return onion_cjson::string_item(object, key, fallback);
}

bool exists(const std::string &path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0;
}

bool safe_part(const std::string &name) {
  return !name.empty() && name.size() < 768 && name.front() != '/' &&
         name.find("..") == std::string::npos &&
         name.find('\\') == std::string::npos;
}

void mkdirs(const std::string &path) {
  for (size_t i = 1; i < path.size(); ++i)
    if (path[i] == '/')
      mkdir(path.substr(0, i).c_str(), 0777);
  mkdir(path.c_str(), 0777);
}

/* The zip holds the app folder, either at its root or inside one folder. */
bool extract(const std::string &zip_path, const std::string &dest) {
  mz_zip_archive zip{};
  if (!mz_zip_reader_init_file(&zip, zip_path.c_str(), 0))
    return false;
  const mz_uint count = mz_zip_reader_get_num_files(&zip);
  std::string strip;
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat st;
    if (mz_zip_reader_file_stat(&zip, i, &st)) {
      const std::string name = st.m_filename;
      const size_t at = name.find("sce_sys/param.json");
      if (at != std::string::npos) {
        strip = name.substr(0, at);
        break;
      }
    }
  }
  bool ok = true;
  for (mz_uint i = 0; i < count && ok; ++i) {
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(&zip, i, &st)) {
      ok = false;
      break;
    }
    std::string name = st.m_filename;
    if (name.compare(0, strip.size(), strip) != 0)
      continue;
    name = name.substr(strip.size());
    if (name.empty())
      continue;
    if (!safe_part(name)) {
      ok = false;
      break;
    }
    const std::string out = dest + "/" + name;
    if (mz_zip_reader_is_file_a_directory(&zip, i)) {
      mkdirs(out);
      continue;
    }
    mkdirs(out.substr(0, out.find_last_of('/')));
    ok = mz_zip_reader_extract_to_file(&zip, i, out.c_str(), 0);
    set_state("running", 50 + static_cast<int>(50.0 * i / count));
  }
  mz_zip_reader_end(&zip);
  return ok;
}

struct Job {
  std::string id;
};

void *install_worker(void *raw) {
  Job *job = static_cast<Job *>(raw);
  const std::string id = job->id;
  delete job;

  std::string text;
  if (!fetch_text(std::string(kApi) + "/apps/" + id + ".json", 256 * 1024, &text))
    text.clear();
  onion_cjson::Root app(text);
  const std::string url =
      app ? str(app.get(), "artifact_url", "") : "";
  const std::string sha =
      app ? str(app.get(), "sha256", "") : "";
  const std::string titleid =
      app ? str(app.get(), "titleid", "") : "";
  const std::string format =
      app ? str(app.get(), "format", "zip") : "";
  if (url.empty() || sha.size() != 64 || titleid.size() != 9 || format != "zip" ||
      !safe_part(titleid)) {
    set_state("error", -1, "catalog");
    s_running.store(false);
    return nullptr;
  }

  mkdirs(kTemp);
  const std::string zip_path = std::string(kTemp) + "/" + titleid + ".zip";
  FILE *file = std::fopen(zip_path.c_str(), "wb");
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  bool ok = file && ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1;
  if (ok) {
    HttpRequest request;
    request.url = url.c_str();
    request.timeout_ms = 120000;
    request.max_body_bytes = kMaxApp;
    Ps5HttpTransport http;
    const long long total = app ? onion_cjson::int_item(app.get(), "size", 0) : 0;
    long long received = 0;
    ok = http.perform(request, [&](const void *data, size_t size) {
           if (std::fwrite(data, 1, size, file) != size)
             return SyncStatus::Io;
           EVP_DigestUpdate(ctx, data, size);
           received += static_cast<long long>(size);
           if (total > 0)
             set_state("running", static_cast<int>(50.0 * received / total));
           return SyncStatus::Ok;
         }) == SyncStatus::Ok;
  }
  if (file)
    std::fclose(file);
  unsigned char digest[32];
  unsigned int length = 0;
  char hex[65] = {};
  if (ok && EVP_DigestFinal_ex(ctx, digest, &length) == 1 && length == 32) {
    for (int i = 0; i < 32; ++i)
      std::snprintf(hex + i * 2, 3, "%02x", digest[i]);
    ok = sha == hex;
    if (!ok)
      set_state("error", -1, "checksum");
  } else if (ok) {
    ok = false;
  }
  EVP_MD_CTX_free(ctx);

  if (ok) {
    const std::string dest = std::string(kAppsRoot) + "/" + titleid;
    const std::string fresh = dest + ".new";
    mkdirs(std::string(kAppsRoot));
    ok = extract(zip_path, fresh) && exists(fresh + "/sce_sys/param.json");
    if (ok) {
      /* The old copy stays as <id>.prev until the next update. */
      const std::string prev = dest + ".prev";
      if (exists(dest)) {
        if (exists(prev))
          rename(prev.c_str(), (prev + ".old").c_str());
        rename(dest.c_str(), prev.c_str());
      }
      ok = rename(fresh.c_str(), dest.c_str()) == 0;
    }
    if (!ok)
      set_state("error", -1, "extract");
  } else if (s_state.error.empty()) {
    set_state("error", -1, "network");
  }
  unlink(zip_path.c_str());
  if (ok)
    set_state("ok", 100);
  LOG_INFO("apps: install %s %s", id.c_str(), ok ? "done" : "failed");
  s_running.store(false);
  return nullptr;
}

} // namespace

std::string list_json() {
  /* The catalog is kept for 30 minutes so the page opens fast. */
  static std::mutex s_cache_mutex;
  static std::string s_index;
  static time_t s_fetched = 0;
  cJSON *out = cJSON_CreateObject();
  cJSON *list = cJSON_AddArrayToObject(out, "apps");
  std::string text;
  {
    std::lock_guard<std::mutex> lock(s_cache_mutex);
    const time_t now = time(nullptr);
    if (s_index.empty() || now - s_fetched > 1800) {
      std::string fresh;
      if (fetch_text(std::string(kApi) + "/index.json", kMaxIndex, &fresh)) {
        s_index = std::move(fresh);
        s_fetched = now;
      }
    }
    text = s_index;
  }
  if (text.empty()) {
    cJSON_AddStringToObject(out, "error", "network");
    return onion_cjson::print_owned(out);
  }
  onion_cjson::Root root(text);
  const cJSON *apps =
      root ? cJSON_GetObjectItemCaseSensitive(root.get(), "apps") : nullptr;
  auto add = [&](const cJSON *app, bool featured) {
    const std::string titleid = str(app, "titleid", "");
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", str(app, "id", "").c_str());
    cJSON_AddStringToObject(item, "name", str(app, "name", "").c_str());
    cJSON_AddStringToObject(item, "category", str(app, "category", "").c_str());
    cJSON_AddStringToObject(item, "version", str(app, "version", "").c_str());
    cJSON_AddBoolToObject(item, "featured", featured);
    cJSON_AddBoolToObject(item, "installed",
                          exists(std::string(kAppsRoot) + "/" + titleid) ||
                              exists("/user/app/" + titleid));
    cJSON_AddBoolToObject(item, "rollback",
                          exists(std::string(kAppsRoot) + "/" + titleid + ".prev"));
    cJSON_AddItemToArray(list, item);
  };
  auto usable = [](const cJSON *app) {
    return str(app, "status", "") == "available" &&
           str(app, "format", "") == "zip";
  };
  for (const char *wanted : kFeatured) {
    const cJSON *app = nullptr;
    cJSON_ArrayForEach(app, apps) {
      if (usable(app) && str(app, "id", "") == wanted) {
        add(app, true);
        break;
      }
    }
  }
  const cJSON *app = nullptr;
  cJSON_ArrayForEach(app, apps) {
    bool featured = false;
    const std::string id = str(app, "id", "");
    for (const char *wanted : kFeatured)
      featured = featured || id == wanted;
    if (usable(app) && !featured)
      if (cJSON_GetArraySize(list) < kMaxListed)
        add(app, false);
  }
  return onion_cjson::print_owned(out);
}

bool install(const std::string &id) {
  if (id.empty() || id.size() > 64 || !safe_part(id) || s_running.exchange(true))
    return false;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_state = State{};
    s_state.state = "running";
    s_state.id = id;
    s_state.progress = 0;
  }
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, install_worker, new Job{id}) != 0) {
    set_state("error", -1, "thread");
    s_running.store(false);
    return false;
  }
  pthread_detach(thread);
  return true;
}

std::string status_json() {
  State copy;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    copy = s_state;
  }
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "state", copy.state.c_str());
  cJSON_AddStringToObject(out, "id", copy.id.c_str());
  cJSON_AddNumberToObject(out, "progress", copy.progress);
  cJSON_AddStringToObject(out, "error", copy.error.c_str());
  return onion_cjson::print_owned(out);
}

bool rollback(const std::string &titleid) {
  if (titleid.size() != 9 || !safe_part(titleid))
    return false;
  const std::string dest = std::string(kAppsRoot) + "/" + titleid;
  const std::string prev = dest + ".prev", swap = dest + ".swap";
  if (!exists(prev))
    return false;
  rename(dest.c_str(), swap.c_str());
  if (rename(prev.c_str(), dest.c_str()) != 0) {
    rename(swap.c_str(), dest.c_str());
    return false;
  }
  rename(swap.c_str(), prev.c_str());
  return true;
}

} // namespace lumen::app_store
