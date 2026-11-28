/* /api/v1/payloads: the Toolbox's Payload Manager and Autostart rules
   (R4), applied by util to the same files the Toolbox and the bootstrapper
   use. Payloads are named by identity only, never by path. */
#include <onion/etahen_plugin.h>
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/payload_rules.hpp"
#include "payload_center/payload_center_install.hpp"
#include "payload_center/payload_center_store.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <set>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <onion/distribution.h>
#include <onion/elf_name.h>
#include <onion/ipc_client.hpp>
#include <onion/notify.h>
#include <onion/payload.h>
#include <onion/payload_config.h>
#include <onion/proc_query.h>
#include <onion/update_files.h>

/* After the C++ headers: it pulls stdatomic.h (see cpp_service.cpp). */
#include "common_utils.h"

extern "C" int sceKernelGetProcessName(int pid, char *name);
extern "C" int sceKernelMprotect(void *addr, size_t len, int prot);

namespace web::api {

namespace {

namespace rules = web::payload_rules;

/* The bootstrapper's list (payload_autostart.c kPayloadDirectories): util is
   not sandboxed, so it sees the same real paths. */
const char *const kDirs[] = {
    "/mnt/usb0/" ONION_DIST_DIR_NAME "/payloads",
    "/mnt/usb1/" ONION_DIST_DIR_NAME "/payloads",
    "/mnt/usb2/" ONION_DIST_DIR_NAME "/payloads",
    "/mnt/usb3/" ONION_DIST_DIR_NAME "/payloads",
    "/mnt/usb0/onionhen/payloads",
    "/mnt/usb0/" ONION_DIST_LEGACY_DIR_NAME "/payloads",
    "/mnt/usb1/onionhen/payloads",
    "/mnt/usb1/" ONION_DIST_LEGACY_DIR_NAME "/payloads",
    "/mnt/usb2/onionhen/payloads",
    "/mnt/usb2/" ONION_DIST_LEGACY_DIR_NAME "/payloads",
    "/mnt/usb3/onionhen/payloads",
    "/mnt/usb3/" ONION_DIST_LEGACY_DIR_NAME "/payloads",
    ONION_DIST_USER_DATA_ROOT "/payloads",
    ONION_DIST_DATA_ROOT "/payloads",
    ONION_ETAHEN_PAYLOAD_DIRS,
};
constexpr const char *kInternal = ONION_DIST_DATA_ROOT "/payloads/";

struct Payloads {
  std::mutex files;      // one writer of markers/configs at a time
  std::mutex start_lock; // guards starting
  std::set<std::string> starting; // ids whose launch thread runs
};
Payloads payloads;

struct Payload {
  std::string id, path, name;
  uint64_t size = 0;
  bool autostart = false;
  OnionPayloadConfig config{};
};

bool internal(const Payload &p) { return p.path.rfind(kInternal, 0) == 0; }

std::string location(const Payload &p) {
  if (internal(p))
    return "internal";
  return p.path.size() > 9 ? p.path.substr(5, 4) : "usb"; /* "/mnt/usbN/..." */
}

/* Every payload, in load order (priority, name, path) like the Toolbox. */
std::vector<Payload> scan() {
  std::vector<Payload> list;
  std::vector<std::pair<dev_t, ino_t>> seen;
  for (const char *directory : kDirs) {
    DIR *dir = opendir(directory);
    if (!dir)
      continue;
    struct stat dst {};
    const bool known =
        fstat(dirfd(dir), &dst) == 0 &&
        std::find(seen.begin(), seen.end(), std::make_pair(dst.st_dev, dst.st_ino)) !=
            seen.end();
    if (known) { /* /user/data and /data, or onionhen/ and OnionHEN/ on FAT */
      closedir(dir);
      continue;
    }
    seen.emplace_back(dst.st_dev, dst.st_ino);
    while (const dirent *entry = readdir(dir)) {
      const size_t n = std::strlen(entry->d_name);
      const bool elf = onion_elf_name_has_suffix(entry->d_name, n) &&
                       onion_elf_name_stem_n(entry->d_name, n) > 0;
      if (!elf && !onion_etahen_plugin_name(entry->d_name))
        continue;
      const std::string path = std::string(directory) + "/" + entry->d_name;
      struct stat st {};
      if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
        continue;
      Payload p;
      char canonical[ONION_PAYLOAD_PATH_SIZE];
      char id[ONION_PAYLOAD_IDENTITY_SIZE];
      if (!onion_payload_canonical_path(path.c_str(), canonical, sizeof(canonical)) ||
          !onion_payload_identity_from_path(path.c_str(), id, sizeof(id)))
        continue;
      p.path = canonical;
      if (internal(p) && rules::valid_id(std::string(entry->d_name, n - 4)))
        continue; /* old staging copies, hidden by the Toolbox too */
      p.id = id;
      if (std::any_of(list.begin(), list.end(),
                      [&](const Payload &o) { return o.id == p.id; }))
        continue;
      p.name = entry->d_name;
      p.size = static_cast<uint64_t>(st.st_size);
      p.autostart = access((path + ".auto_start").c_str(), F_OK) == 0;
      (void)onion_payload_config_load(path.c_str(), &p.config);
      list.push_back(std::move(p));
    }
    closedir(dir);
  }
  std::sort(list.begin(), list.end(), [](const Payload &a, const Payload &b) {
    return onion_payload_compare(a.config.priority, a.path.c_str(),
                                 b.config.priority, b.path.c_str()) < 0;
  });
  return list;
}

/* The payload named by {id}; false answers 400/404. */
bool find(const Request &req, Response &res, Payload *out,
          std::vector<Payload> *all = nullptr) {
  const auto it = req.params.find("id");
  const std::string id = it == req.params.end() ? std::string() : it->second;
  if (!rules::valid_id(id)) {
    fail(res, 400, "invalid_id", "A payload id is p followed by 16 hex digits.");
    return false;
  }
  std::vector<Payload> list = scan();
  for (const Payload &p : list)
    if (p.id == id) {
      *out = p;
      if (all)
        *all = std::move(list);
      return true;
    }
  fail(res, 404, "not_found", "No such payload.");
  return false;
}

bool starting(const std::string &id) {
  std::lock_guard<std::mutex> g(payloads.start_lock);
  return payloads.starting.count(id) != 0;
}

/* Priorities 999, 989, ... in this order; false when a file was not saved. */
bool save_order(const std::vector<std::string> &ids,
                const std::vector<Payload> &all) {
  bool saved = true;
  for (size_t i = 0; i < ids.size(); ++i)
    for (const Payload &p : all)
      if (p.id == ids[i]) {
        OnionPayloadConfig config = p.config;
        config.priority = rules::priority_for_rank(i);
        saved = onion_payload_config_save(p.path.c_str(), &config) && saved;
      }
  return saved;
}

std::vector<std::string> enabled_ids(const std::vector<Payload> &all) {
  std::vector<std::string> ids;
  for (const Payload &p : all)
    if (p.autostart)
      ids.push_back(p.id);
  return ids;
}

cJSON *payload_json(const Payload &p) {
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "id", p.id.c_str());
  cJSON_AddStringToObject(item, "name", p.name.c_str());
  cJSON_AddStringToObject(item, "location", location(p).c_str());
  cJSON_AddNumberToObject(item, "size", static_cast<double>(p.size));
  cJSON_AddBoolToObject(item, "running", onion_payload_running(p.id.c_str()));
  cJSON_AddBoolToObject(item, "starting", starting(p.id));
  cJSON_AddBoolToObject(item, "autostart", p.autostart);
  cJSON_AddNumberToObject(item, "priority", p.config.priority);
  cJSON_AddNumberToObject(item, "delay", p.config.delay_seconds);
  cJSON_AddBoolToObject(item, "removable", internal(p));
  onion::payload_center::ItemMeta meta;
  if (internal(p) && onion::payload_center::read_meta(p.path, &meta)) {
    cJSON *catalog = cJSON_AddObjectToObject(item, "catalog");
    cJSON_AddStringToObject(catalog, "name", meta.name.c_str());
    cJSON_AddStringToObject(catalog, "version", meta.item_version.c_str());
    cJSON_AddStringToObject(catalog, "source", meta.source_name.c_str());
  } else {
    cJSON_AddNullToObject(item, "catalog");
  }
  return item;
}

void list_payloads(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  /* Read only: the master switch lives in ShellUI's settings (R4 1.7). */
  cJSON_AddBoolToObject(data, "autostart_enabled", g_settings.snapshot().payload_autostart_enabled);
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const Payload &p : scan())
    cJSON_AddItemToArray(items, payload_json(p));
  ok(res, data);
}

void get_payload(Request &req, Response &res) {
  Payload p;
  if (find(req, res, &p))
    ok(res, payload_json(p));
}

/* The bootstrapper's guard (kstuff_probe.c): mprotect RWX only works once
   kstuff patched the kernel. Two kstuffs panic the console. */
bool kstuff_running() {
  static char probe[100];
  return sceKernelMprotect(probe, sizeof(probe), 0x7) == 0;
}

/* payload_autostart.c is_hen_copy: a copy of the HEN starts a second
   bootstrapper. */
bool hen_copy(const std::string &path) {
  rules::TagScanner tag(ONION_HEN_VERSION_TAG_PREFIX);
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return false;
  std::vector<char> buf(64 * 1024);
  ssize_t n;
  while (!tag.found() && (n = read(fd, buf.data(), buf.size())) > 0)
    tag.feed(buf.data(), static_cast<size_t>(n));
  close(fd);
  return tag.found();
}

struct LaunchJob {
  std::string id, path;
};

/* A launch waits up to 120 s for the loader: never on a connection thread. */
void *launch_thread(void *arg) {
  LaunchJob *job = static_cast<LaunchJob *>(arg);
  const bool launched = load_payload_with_key(job->path.c_str(), job->id.c_str());
  onion_notify(true, launched ? "notify.payload.launched" : "notify.payload.load_failed",
               job->path.c_str(), job->id.c_str());
  {
    std::lock_guard<std::mutex> g(payloads.start_lock);
    payloads.starting.erase(job->id);
  }
  changed("payloads");
  delete job;
  return nullptr;
}

void run_payload(Request &req, Response &res) {
  Payload p;
  if (!find(req, res, &p))
    return;
  if (onion_payload_running(p.id.c_str())) {
    ok(res, payload_json(p)); /* the Toolbox keeps the running instance too */
    return;
  }
  if (!may_start(p.name, res))
    return;
  if (hen_copy(p.path)) {
    fail(res, 409, "hen_copy", "This file is a copy of Lumen.");
    return;
  }
  {
    std::lock_guard<std::mutex> g(payloads.start_lock);
    if (!payloads.starting.insert(p.id).second) {
      fail(res, 409, "starting", "This payload is already starting.");
      return;
    }
  }
  auto *job = new LaunchJob{p.id, p.path};
  pthread_t thread;
  if (pthread_create(&thread, nullptr, launch_thread, job) != 0) {
    {
      std::lock_guard<std::mutex> g(payloads.start_lock);
      payloads.starting.erase(p.id);
    }
    delete job;
    fail(res, 500, "thread_failed", "The launch could not be started.");
    return;
  }
  pthread_detach(thread);
  changed("payloads");
  ok(res, payload_json(p), 202);
}

/* Kills only the PID the payload's own PID file names (crit kills any pid). */
bool stop(const Payload &p) {
  if (!onion_payload_running(p.id.c_str()))
    return false;
  char pid_path[256];
  onion_payload_pid_path(pid_path, sizeof(pid_path), p.id.c_str());
  const pid_t pid = onion_payload_read_pid_file(pid_path);
  char name[32] = {};
  if (pid <= 1 || sceKernelGetProcessName(static_cast<int>(pid), name) < 0) {
    unlink(pid_path);
    return false;
  }
  IPC_Client::getInstance(false).ForceKillPID(static_cast<int>(pid));
  unlink(pid_path);
  onion_notify(true, "notify.process.killed", p.name.c_str());
  return true;
}

void stop_payload(Request &req, Response &res) {
  Payload p;
  if (!find(req, res, &p))
    return;
  if (!stop(p)) {
    fail(res, 409, "not_running", "This payload is not running.");
    return;
  }
  changed("payloads");
  ok(res, payload_json(p));
}

/* {autostart?, priority?, delay?}: all checked before anything is written. */
void patch_payload(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *autostart = onion_cjson::item(body.get(), "autostart");
  const cJSON *priority = onion_cjson::item(body.get(), "priority");
  const cJSON *delay = onion_cjson::item(body.get(), "delay");
  if ((!autostart && !priority && !delay) || (autostart && !cJSON_IsBool(autostart)) ||
      (priority && (!cJSON_IsNumber(priority) || priority->valuedouble < 0 ||
                    priority->valuedouble > ONION_PAYLOAD_PRIORITY_MAX ||
                    priority->valuedouble != priority->valueint)) ||
      (delay && (!cJSON_IsNumber(delay) || delay->valuedouble != delay->valueint ||
                 !rules::valid_delay(delay->valueint)))) {
    fail(res, 400, "invalid_value",
         "Send autostart (bool), priority (0-999) and/or delay (0-300 s).");
    return;
  }
  if (cJSON_IsTrue(autostart) && !require_trusted(req, res))
    return;
  std::lock_guard<std::mutex> g(payloads.files);
  Payload p;
  std::vector<Payload> all;
  if (!find(req, res, &p, &all))
    return;
  bool saved = true;
  if (priority || delay) {
    OnionPayloadConfig config = p.config;
    if (priority)
      config.priority = priority->valueint;
    if (delay)
      config.delay_seconds = delay->valueint;
    saved = onion_payload_config_save(p.path.c_str(), &config);
  }
  if (saved && autostart) {
    const std::string marker = p.path + ".auto_start";
    if (!cJSON_IsTrue(autostart)) {
      /* A running payload keeps running; only the boot marker goes. */
      saved = unlink(marker.c_str()) == 0 || errno == ENOENT;
    } else if (!p.autostart) {
      std::vector<Payload> fresh = scan(); /* the priority above may be new */
      saved = save_order(rules::order_with(enabled_ids(fresh), p.id), fresh);
      const int fd = open(marker.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0666);
      saved = fd >= 0 && saved;
      if (fd >= 0)
        close(fd);
    }
  }
  if (!saved) {
    fail(res, 500, "io", "The payload settings could not be saved.");
    return;
  }
  changed("payloads");
  list_payloads(req, res);
}

void put_order(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *array = onion_cjson::item(body.get(), "ids");
  std::vector<std::string> ids;
  const cJSON *it = nullptr;
  cJSON_ArrayForEach(it, array) {
    if (!cJSON_IsString(it) || !rules::valid_id(it->valuestring)) {
      ids.clear();
      break;
    }
    ids.push_back(it->valuestring);
  }
  std::lock_guard<std::mutex> g(payloads.files);
  const std::vector<Payload> all = scan();
  if (!cJSON_IsArray(array) || !rules::valid_order(ids, enabled_ids(all))) {
    fail(res, 400, "invalid_order",
         "ids must name every autostart payload exactly once.");
    return;
  }
  if (!save_order(ids, all)) {
    fail(res, 500, "io", "The order could not be saved.");
    return;
  }
  changed("payloads");
  list_payloads(req, res);
}

void delete_payload(Request &req, Response &res) {
  std::lock_guard<std::mutex> g(payloads.files);
  Payload p;
  if (!find(req, res, &p))
    return;
  if (!internal(p)) {
    fail(res, 409, "not_removable",
         "Payloads on a USB drive are not deleted; turn autostart off instead.");
    return;
  }
  if (starting(p.id)) {
    fail(res, 409, "starting", "This payload is starting; try again shortly.");
    return;
  }
  stop(p); /* like the Toolbox: a running payload is stopped first */
  const auto removed = onion::payload_center::remove_payload_by_identity(p.id);
  if (!removed.ok) {
    fail(res, 500, "io", "The payload could not be deleted.");
    return;
  }
  changed("payloads");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "id", p.id.c_str());
  ok(res, data);
}

} // namespace

bool may_start(const std::string &name, Response &res) {
  if (strncasecmp(name.c_str(), "kstuff", 6) == 0 && kstuff_running()) {
    fail(res, 409, "kstuff_running", "kstuff is already running.");
    return false;
  }
  if (strncasecmp(name.c_str(), "shadowmount", 11) == 0 &&
      onion_find_pid_substr("shadowmount") > 0) {
    fail(res, 409, "already_running", "ShadowMountPlus is already running.");
    return false;
  }
  return true;
}

cJSON *payload_item(const std::string &id) {
  for (const Payload &p : scan())
    if (p.id == id)
      return payload_json(p);
  return nullptr;
}

void register_payloads() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/payloads", Authed, list_payloads);
  route(Method::Post, "/api/v1/payloads", kDanger | Streamed, upload_payload);
  route(Method::Put, "/api/v1/payloads/order", Authed | Mutating, put_order);
  route(Method::Get, "/api/v1/payloads/{id}", Authed, get_payload);
  route(Method::Patch, "/api/v1/payloads/{id}", Authed | Mutating, patch_payload);
  route(Method::Delete, "/api/v1/payloads/{id}", kDanger, delete_payload);
  route(Method::Post, "/api/v1/payloads/{id}/run", kDanger, run_payload);
  route(Method::Post, "/api/v1/payloads/{id}/stop", kDanger, stop_payload);
}

} // namespace web::api
