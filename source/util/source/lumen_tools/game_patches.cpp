#include "lumen_tools/game_patches.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "onion_cjson.hpp"

#include <onion/log.h>
#include <onion/platform.h>

#include <miniz.h>

#include <atomic>
#include <dirent.h>
#include <cstdio>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace lumen::game_patches {
namespace {

using onion::cheats::sync::HttpRequest;
using onion::cheats::sync::Ps5HttpTransport;
using onion::cheats::sync::SyncStatus;

constexpr const char *kBundle =
    "https://github.com/illusionyy/PS-Game-Patch/releases/latest/download/patch1.zip";
constexpr const char *kZipPath = "/data/lumen/tmp/patch1.zip";
/* Lumen keeps the patches here. activate() hands them to ps-patch-system. */
constexpr const char *kPatchRoot = "/data/lumen/patches";
constexpr const char *kEngineRoot = "/data/user/patches";
constexpr size_t kMaxZip = 64 * 1024 * 1024;

struct State {
  std::string state = "idle", error;
  int written = 0;
};
std::mutex s_mutex;
State s_state;
std::atomic<bool> s_running{false};

void set_state(const std::string &state, int written, const std::string &error) {
  std::lock_guard<std::mutex> lock(s_mutex);
  s_state.state = state;
  s_state.written = written;
  s_state.error = error;
}

void mkdirs(const std::string &path) {
  for (size_t i = 1; i < path.size(); ++i)
    if (path[i] == '/')
      mkdir(path.substr(0, i).c_str(), 0777);
  mkdir(path.c_str(), 0777);
}

bool safe(const std::string &name) {
  return !name.empty() && name.front() != '/' &&
         name.find("..") == std::string::npos &&
         name.find('\\') == std::string::npos;
}

/* The bundle holds patches/xml_orbis, patches/xml_prospero and so on. */
int extract(const char *zip_path) {
  mz_zip_archive zip{};
  if (!mz_zip_reader_init_file(&zip, zip_path, 0))
    return -1;
  int written = 0;
  const mz_uint count = mz_zip_reader_get_num_files(&zip);
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(&zip, i, &st) ||
        mz_zip_reader_is_file_a_directory(&zip, i))
      continue;
    std::string name = st.m_filename;
    if (name.compare(0, 8, "patches/") != 0)
      continue;
    name = name.substr(8);
    if (!safe(name))
      continue;
    const std::string out = std::string(kPatchRoot) + "/" + name;
    mkdirs(out.substr(0, out.find_last_of('/')));
    if (mz_zip_reader_extract_to_file(&zip, i, out.c_str(), 0) &&
        name.size() > 4 && name.compare(name.size() - 4, 4, ".xml") == 0)
      ++written;
  }
  mz_zip_reader_end(&zip);
  return written;
}

void *sync_worker(void *) {
  mkdirs("/data/lumen/tmp");
  FILE *file = std::fopen(kZipPath, "wb");
  bool ok = file != nullptr;
  if (ok) {
    HttpRequest request;
    request.url = kBundle;
    request.timeout_ms = 120000;
    request.max_body_bytes = kMaxZip;
    Ps5HttpTransport http;
    ok = http.perform(request, [&](const void *data, size_t size) {
           return std::fwrite(data, 1, size, file) == size ? SyncStatus::Ok
                                                           : SyncStatus::Io;
         }) == SyncStatus::Ok;
    std::fclose(file);
  }
  const int written = ok ? extract(kZipPath) : -1;
  unlink(kZipPath);
  ok = written >= 0;
  set_state(ok ? "ok" : "error", ok ? written : 0, ok ? "" : "network");
  LOG_INFO("patches: %d patch files", written);
  if (ok)
    onion_notify(true, "notify.patches.done_fmt", written);
  s_running.store(false);
  return nullptr;
}

} // namespace

bool sync() {
  if (s_running.exchange(true))
    return false;
  set_state("running", 0, "");
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, sync_worker, nullptr) != 0) {
    set_state("error", 0, "thread");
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
  cJSON_AddNumberToObject(out, "written", copy.written);
  cJSON_AddStringToObject(out, "error", copy.error.c_str());
  return onion_cjson::print_owned(out);
}

} // namespace lumen::game_patches

namespace lumen::game_patches {
namespace {

int link_tree(const std::string &from, const std::string &to) {
  int count = 0;
  DIR *dir = opendir(from.c_str());
  if (!dir)
    return 0;
  mkdirs(to);
  while (const dirent *e = readdir(dir)) {
    const std::string name = e->d_name;
    if (name == "." || name == "..")
      continue;
    const std::string src = from + "/" + name, dst = to + "/" + name;
    struct stat st {};
    if (stat(src.c_str(), &st) != 0)
      continue;
    if (S_ISDIR(st.st_mode)) {
      count += link_tree(src, dst);
    } else {
      unlink(dst.c_str());
      if (link(src.c_str(), dst.c_str()) == 0)
        ++count;
    }
  }
  closedir(dir);
  return count;
}

/* Drops engine files whose source in Lumen's folder is gone. */
void prune_tree(const std::string &from, const std::string &to) {
  DIR *dir = opendir(to.c_str());
  if (!dir)
    return;
  while (const dirent *e = readdir(dir)) {
    const std::string name = e->d_name;
    if (name == "." || name == "..")
      continue;
    const std::string src = from + "/" + name, dst = to + "/" + name;
    struct stat st {};
    if (stat(dst.c_str(), &st) != 0)
      continue;
    if (S_ISDIR(st.st_mode))
      prune_tree(src, dst);
    else if (access(src.c_str(), F_OK) != 0)
      unlink(dst.c_str());
  }
  closedir(dir);
}

} // namespace

int activate() {
  prune_tree(kPatchRoot, kEngineRoot);
  const int count = link_tree(kPatchRoot, kEngineRoot);
  LOG_INFO("patches: %d files handed to the engine", count);
  return count;
}

} // namespace lumen::game_patches
