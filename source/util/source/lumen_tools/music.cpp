#include "lumen_tools/music.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "onion_cjson.hpp"
#include "payload_center/payload_center_store.hpp"

#include <onion/log.h>
#include <onion/platform.h>

#include <miniz.h>
#include <openssl/evp.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <pthread.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace lumen::music {
namespace {

using onion::cheats::sync::HttpRequest;
using onion::cheats::sync::Ps5HttpTransport;
using onion::cheats::sync::SyncStatus;

constexpr const char *kRelease =
    "https://api.github.com/repos/stupiditytries/librespot-ps5/releases/latest";
constexpr const char *kZipPath = "/data/lumen/tmp/music.zip";
constexpr const char *kVersionPath = "/data/lumen/music.version";
/* The release zip carries both; Kabuki has to run first. */
constexpr const char *kFiles[] = {"kabuki-ps5.elf", "librespot-ps5.elf"};
constexpr size_t kMaxZip = 64 * 1024 * 1024;

struct State {
  std::string state = "idle", error, version;
};
std::mutex s_mutex;
State s_state;
std::atomic<bool> s_running{false};

void set_state(const std::string &state, const std::string &error) {
  std::lock_guard<std::mutex> lock(s_mutex);
  s_state.state = state;
  s_state.error = error;
}

bool fetch(const std::string &url, size_t limit, FILE *file, std::string *text) {
  HttpRequest request;
  request.url = url.c_str();
  request.timeout_ms = 180000;
  request.max_body_bytes = limit;
  request.user_agent = "Lumen"; // GitHub's API refuses requests without one
  Ps5HttpTransport http;
  return http.perform(request, [&](const void *data, size_t size) {
           if (file)
             return std::fwrite(data, 1, size, file) == size ? SyncStatus::Ok
                                                             : SyncStatus::Io;
           text->append(static_cast<const char *>(data), size);
           return SyncStatus::Ok;
         }) == SyncStatus::Ok;
}

std::string sha256(const void *data, size_t size) {
  unsigned char digest[EVP_MAX_MD_SIZE];
  unsigned int length = 0;
  EVP_Digest(data, size, digest, &length, EVP_sha256(), nullptr);
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  for (unsigned int i = 0; i < length; ++i) {
    out.push_back(kHex[digest[i] >> 4]);
    out.push_back(kHex[digest[i] & 15]);
  }
  return out;
}

/* "<hash>  <name>" lines from SHA256SUMS.txt. */
std::string expected_hash(const std::string &sums, const char *name) {
  std::istringstream lines(sums);
  std::string hash, file;
  while (lines >> hash >> file)
    if (file == name)
      return hash;
  return {};
}

/* Takes the two ELFs out of the zip, each checked against the release sums. */
bool install(const std::string &sums, std::string *error) {
  mz_zip_archive zip{};
  if (!mz_zip_reader_init_file(&zip, kZipPath, 0)) {
    *error = "zip";
    return false;
  }
  bool ok = true;
  for (const char *name : kFiles) {
    const int index = mz_zip_reader_locate_file(&zip, name, nullptr, MZ_ZIP_FLAG_IGNORE_PATH);
    size_t size = 0;
    void *data = index < 0 ? nullptr
                           : mz_zip_reader_extract_to_heap(&zip, index, &size, 0);
    const std::string want = expected_hash(sums, name);
    if (!data || want.empty() || sha256(data, size) != want) {
      *error = data ? "hash" : "missing";
      mz_free(data);
      ok = false;
      break;
    }
    const std::string path =
        std::string(onion::payload_center::kPayloadDir) + "/" + name;
    const std::string temp = path + ".part";
    FILE *out = std::fopen(temp.c_str(), "wb");
    const bool written = out && std::fwrite(data, 1, size, out) == size;
    if (out)
      std::fclose(out);
    mz_free(data);
    if (!written || rename(temp.c_str(), path.c_str()) != 0) {
      unlink(temp.c_str());
      *error = "write";
      ok = false;
      break;
    }
  }
  mz_zip_reader_end(&zip);
  return ok;
}

void *get_worker(void *) {
  std::string error, version;
  std::string release;
  std::string zip_url, sums_url;
  if (fetch(kRelease, 512 * 1024, nullptr, &release)) {
    onion_cjson::Root parsed(release);
    const cJSON *assets =
        parsed ? cJSON_GetObjectItemCaseSensitive(parsed.get(), "assets") : nullptr;
    version = parsed ? onion_cjson::string_item(parsed.get(), "tag_name", "") : "";
    const cJSON *asset = nullptr;
    cJSON_ArrayForEach(asset, assets) {
      const std::string name = onion_cjson::string_item(asset, "name", "");
      const std::string url = onion_cjson::string_item(asset, "browser_download_url", "");
      if (name.size() > 4 && name.compare(name.size() - 4, 4, ".zip") == 0)
        zip_url = url;
      else if (name == "SHA256SUMS.txt")
        sums_url = url;
    }
  }
  std::string sums;
  if (zip_url.empty() || sums_url.empty() ||
      !fetch(sums_url, 64 * 1024, nullptr, &sums))
    error = "network";
  if (error.empty()) {
    mkdir("/data/lumen/tmp", 0777);
    mkdir(onion::payload_center::kPayloadDir, 0777);
    FILE *file = std::fopen(kZipPath, "wb");
    const bool ok = file && fetch(zip_url, kMaxZip, file, nullptr);
    if (file)
      std::fclose(file);
    if (!ok)
      error = "network";
    else
      install(sums, &error);
    unlink(kZipPath);
  }
  if (error.empty()) {
    if (FILE *f = std::fopen(kVersionPath, "w")) {
      std::fputs(version.c_str(), f);
      std::fclose(f);
    }
    std::lock_guard<std::mutex> lock(s_mutex);
    s_state.version = version;
  }
  set_state(error.empty() ? "ok" : "error", error);
  LOG_INFO("music: %s %s", version.c_str(), error.empty() ? "installed" : error.c_str());
  onion_notify(true, error.empty() ? "notify.music.ready" : "notify.music.failed");
  s_running.store(false);
  return nullptr;
}

bool installed() {
  for (const char *name : kFiles)
    if (access((std::string(onion::payload_center::kPayloadDir) + "/" + name).c_str(),
               F_OK) != 0)
      return false;
  return true;
}

std::string saved_version() {
  char buf[64] = {};
  if (FILE *f = std::fopen(kVersionPath, "r")) {
    if (!std::fgets(buf, sizeof(buf), f))
      buf[0] = 0;
    std::fclose(f);
  }
  return buf;
}

} // namespace

bool get() {
  if (s_running.exchange(true))
    return false;
  set_state("running", "");
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, get_worker, nullptr) != 0) {
    set_state("error", "thread");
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
  if (copy.version.empty())
    copy.version = saved_version();
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "state", copy.state.c_str());
  cJSON_AddStringToObject(out, "version", copy.version.c_str());
  cJSON_AddStringToObject(out, "error", copy.error.c_str());
  cJSON_AddBoolToObject(out, "installed", installed());
  return onion_cjson::print_owned(out);
}

} // namespace lumen::music
