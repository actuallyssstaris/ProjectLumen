#include "lumen_tools/onboarding.hpp"

#include "connect/bridge.hpp"
#include "connect/server_internal.hpp"
#include "onion_cjson.hpp"

#include <onion/distribution.h>
#include <onion/log.h>
#include <onion/settings.hpp>

#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace lumen::onboarding {
namespace {

constexpr const char *kHome = "/data/homebrew";
constexpr const char *kSetupId = "LUMN00001";
constexpr const char *kLumenId = "LUMN00002";
constexpr const char *kDone = ONION_DIST_USER_DATA_ROOT "/.welcome_done";
constexpr const char *kAniketos = "/user/data/AniketosHEN";
constexpr const char *kOnionHen = ONION_DIST_LEGACY_USER_DATA_ROOT;

bool exists(const std::string &path) { return access(path.c_str(), F_OK) == 0; }

bool touch(const char *path) {
  mkdir(ONION_DIST_USER_DATA_ROOT, 0777);
  FILE *f = std::fopen(path, "wb");
  if (!f)
    return false;
  std::fclose(f);
  return true;
}

/* Writes only when the bytes differ, so a tile is not re-registered for nothing. */
bool write_file(const std::string &path, const void *data, size_t size) {
  if (FILE *f = std::fopen(path.c_str(), "rb")) {
    std::string old(size + 1, '\0');
    const size_t n = std::fread(old.data(), 1, old.size(), f);
    std::fclose(f);
    if (n == size && std::memcmp(old.data(), data, size) == 0)
      return true;
  }
  const std::string temp = path + ".tmp";
  FILE *f = std::fopen(temp.c_str(), "wb");
  if (!f)
    return false;
  const bool ok = std::fwrite(data, 1, size, f) == size;
  std::fclose(f);
  if (!ok || rename(temp.c_str(), path.c_str()) != 0) {
    unlink(temp.c_str());
    return false;
  }
  return true;
}

void remove_tree(const std::string &path) {
  if (DIR *dir = opendir(path.c_str())) {
    while (const dirent *e = readdir(dir)) {
      if (!std::strcmp(e->d_name, ".") || !std::strcmp(e->d_name, ".."))
        continue;
      const std::string child = path + "/" + e->d_name;
      struct stat st {};
      if (lstat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
        remove_tree(child);
      else
        unlink(child.c_str());
    }
    closedir(dir);
  }
  rmdir(path.c_str());
}

int port() {
  onion::Settings s{};
  onion::settings_load(&s);
  return s.connect_server_port >= 1024 && s.connect_server_port <= 65535
             ? s.connect_server_port
             : 5055;
}

std::string link(const char *fragment) {
  return "http://127.0.0.1:" + std::to_string(port()) + "/?lk=" + web::local_key() +
         fragment;
}

bool write_tile(const char *id, const char *name, const std::string &deeplink) {
  const std::string dir = std::string(kHome) + "/" + id;
  mkdir(kHome, 0777);
  mkdir(dir.c_str(), 0777);
  mkdir((dir + "/sce_sys").c_str(), 0777);

  cJSON *param = cJSON_CreateObject();
  cJSON_AddNumberToObject(param, "applicationCategoryType", 66048);
  cJSON_AddStringToObject(param, "titleId", id);
  cJSON_AddStringToObject(param, "deeplinkUri", deeplink.c_str());
  cJSON *names = cJSON_AddObjectToObject(param, "localizedParameters");
  cJSON_AddStringToObject(names, "defaultLanguage", "en-US");
  cJSON_AddStringToObject(cJSON_AddObjectToObject(names, "en-US"), "titleName", name);
  const std::string json = onion_cjson::print_owned(param);

  static const char kEboot[] = "Lumen home-screen tile: opens the browser\n";
  const web::SiteFile *icon = web::site_find(web::kSiteFiles, "/icons/icon-512.png");
  bool ok = write_file(dir + "/sce_sys/param.json", json.data(), json.size()) &&
            write_file(dir + "/eboot.bin", kEboot, sizeof(kEboot) - 1);
  if (ok && icon)
    ok = write_file(dir + "/sce_sys/icon0.png", icon->data,
                    static_cast<size_t>(*icon->size));
  LOG_INFO("onboarding: tile %s %s", id, ok ? "ready" : "not written");
  return ok;
}

/* Opens setup once ShadowMountPlus has put its tile on the home screen. */
void *open_setup(void *) {
  const std::string registered = std::string("/user/app/") + kSetupId + "/mount.lnk";
  for (int i = 0; i < 120 && !(web::bridge_connected() && exists(registered)); ++i)
    sleep(2);
  sleep(3);
  std::string out;
  const std::string args = std::string("{\"title_id\":\"") + kSetupId + "\"}";
  const bool ok = web::bridge_call("apps.launch", args, out, 15000);
  LOG_INFO("onboarding: open setup %s", ok ? "done" : out.c_str());
  return nullptr;
}

/* After the page has its answer: close the browser and swap the tiles. */
void *swap_tiles(void *) {
  sleep(2);
  std::string out;
  (void)web::bridge_call("apps.close", "{}", out, 10000);
  remove_tree(std::string(kHome) + "/" + kSetupId);
  write_tile(kLumenId, "Lumen", link("&ps5=1"));
  return nullptr;
}

void detached(void *(*fn)(void *)) {
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, fn, nullptr) == 0)
    pthread_detach(thread);
}

} // namespace

void start() {
  if (exists(kDone)) {
    if (exists(std::string(kHome) + "/" + kSetupId))
      remove_tree(std::string(kHome) + "/" + kSetupId);
    write_tile(kLumenId, "Lumen", link("&ps5=1")); /* keeps the port and key current */
    return;
  }
  if (write_tile(kSetupId, "Lumen Setup", link("&ps5=1#/welcome")))
    detached(open_setup);
}

std::string status_json() {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddBoolToObject(out, "done", exists(kDone));
  cJSON_AddBoolToObject(out, "onionhen", exists(kOnionHen));
  cJSON_AddBoolToObject(out, "aniketos", exists(kAniketos));
  return onion_cjson::print_owned(out);
}

bool finish(const std::string &import) {
  if (import == "onionhen" && exists(kOnionHen))
    touch(ONION_DIST_USER_DATA_ROOT "/import_onionhen");
  else if (import == "aniketos" && exists(kAniketos))
    touch(ONION_DIST_USER_DATA_ROOT "/import_aniketos");
  if (!touch(kDone))
    return false;
  detached(swap_tiles);
  return true;
}

} // namespace lumen::onboarding
