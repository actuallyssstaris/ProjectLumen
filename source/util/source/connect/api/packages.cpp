/* /api/v1/packages: the .pkg files the Aniketos button's "Install packages"
   lists (/data, /data/pkg one folder down, the root of each USB/extended
   drive), uploads and downloads into /data/pkg, and installs through ShellUI
   (op packages.install = the menu's own install). Ids, never paths. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "connect/package_rules.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "pkg_meta.hpp"
#include "remote_apps.hpp"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

namespace rules = web::package_rules;
using onion::cheats::sync::SyncStatus;

constexpr const char *kPackageDir = "/data/pkg";
constexpr size_t kMaxListed = 200;
constexpr int kInstallTimeoutMs = 20000;
constexpr const char *kDownloadTemp = ".download.part"; /* hidden: lists skip it */

/* ---- listing --------------------------------------------------------------- */

struct Found {
  std::string path;
  uint64_t size = 0;
  long long mtime = 0;
};

/* Every .pkg under @folder, @depth folders down; hidden ones passed over
   (uploads in progress are hidden). */
void collect(const std::string &folder, int depth, std::vector<Found> &out) {
  DIR *dir = opendir(folder.c_str());
  if (!dir)
    return;
  std::vector<std::string> folders;
  while (const dirent *entry = readdir(dir)) {
    if (entry->d_name[0] == '.' || out.size() >= kMaxListed)
      continue;
    const std::string path = folder + "/" + entry->d_name;
    struct stat st {};
    if (stat(path.c_str(), &st) != 0)
      continue;
    if (S_ISREG(st.st_mode) && rules::ends_with_nocase(entry->d_name, ".pkg"))
      out.push_back({path, static_cast<uint64_t>(st.st_size),
                     static_cast<long long>(st.st_mtime)});
    else if (S_ISDIR(st.st_mode) && depth > 0)
      folders.push_back(path);
  }
  closedir(dir);
  for (const std::string &path : folders)
    collect(path, depth - 1, out);
}

std::vector<Found> scan() {
  std::vector<Found> found;
  collect("/data", 0, found);
  collect(kPackageDir, 1, found);
  for (int drive = 0; drive < 8; ++drive)
    collect("/mnt/usb" + std::to_string(drive), 0, found);
  for (int drive = 0; drive < 2; ++drive)
    collect("/mnt/ext" + std::to_string(drive), 0, found);
  return found;
}

struct Meta {
  uint64_t size = 0;
  long long mtime = 0;
  std::string content_id, title_id;
  remote_apps::Meta app;
  bool icon = false;
};

std::mutex cache_mu;
std::map<std::string, Meta> cache; /* by path; re-read when size/mtime change */

Meta read_meta(const Found &f) {
  Meta m;
  m.size = f.size;
  m.mtime = f.mtime;
  const int fd = open(f.path.c_str(), O_RDONLY);
  if (fd < 0)
    return m;
  const pkg_meta::ReadAt read = pkg_meta::fd_reader(fd);
  const pkg_meta::Table table = pkg_meta::read_table(read);
  m.content_id = pkg_meta::content_id(table);
  if (!m.content_id.empty())
    m.title_id = m.content_id.substr(7, 9);
  const std::vector<uint8_t> sfo =
      pkg_meta::entry(read, table, pkg_meta::kSfo, pkg_meta::kMaxMeta);
  if (Json j = json(remote_apps::sfo_json(std::string(sfo.begin(), sfo.end())))) {
    m.app = remote_apps::meta_from_sfo(m.title_id, j.get());
  } else {
    const std::vector<uint8_t> text =
        pkg_meta::entry(read, table, pkg_meta::kParamJson, pkg_meta::kMaxMeta);
    if (Json p = json(remote_apps::param_json(std::string(text.begin(), text.end()))))
      m.app = remote_apps::meta_from_param(m.title_id, p.get());
  }
  if (m.app.platform.empty() && !table.rows.empty())
    m.app.platform = table.ps5 ? "ps5" : "ps4";
  m.icon = pkg_meta::has_entry(table, pkg_meta::kIcon);
  close(fd);
  return m;
}

Meta meta_for(const Found &f) {
  {
    std::lock_guard<std::mutex> lock(cache_mu);
    const auto it = cache.find(f.path);
    if (it != cache.end() && it->second.size == f.size && it->second.mtime == f.mtime)
      return it->second;
  }
  Meta m = read_meta(f); /* outside the lock: a slow USB drive */
  std::lock_guard<std::mutex> lock(cache_mu);
  if (cache.size() > kMaxListed * 2)
    cache.clear();
  cache[f.path] = m;
  return m;
}

std::string file_name(const std::string &path) {
  return path.substr(path.find_last_of('/') + 1);
}

cJSON *item_json(const Found &f) {
  const Meta m = meta_for(f);
  const std::string id = rules::file_id(f.path);
  const std::string name = file_name(f.path);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "id", id.c_str());
  cJSON_AddStringToObject(o, "name", name.c_str());
  cJSON_AddStringToObject(o, "title",
                          m.app.title.empty() ? name.substr(0, name.size() - 4).c_str()
                                              : m.app.title.c_str());
  cJSON_AddStringToObject(o, "title_id", m.title_id.c_str());
  cJSON_AddStringToObject(o, "content_id", m.content_id.c_str());
  cJSON_AddStringToObject(o, "version", m.app.version.c_str());
  if (m.app.platform.empty())
    cJSON_AddNullToObject(o, "platform"); /* not a package we can read */
  else
    cJSON_AddStringToObject(o, "platform", m.app.platform.c_str());
  const std::string where = rules::location(f.path);
  cJSON_AddStringToObject(o, "location", where.c_str());
  cJSON_AddStringToObject(o, "folder", f.path.substr(0, f.path.find_last_of('/')).c_str());
  cJSON_AddNumberToObject(o, "size", static_cast<double>(f.size));
  cJSON_AddBoolToObject(o, "removable", where == "internal");
  if (m.icon)
    cJSON_AddStringToObject(o, "icon", ("/api/v1/packages/" + id + "/icon").c_str());
  else
    cJSON_AddNullToObject(o, "icon");
  return o;
}

/* The {id} path parameter (or @id) in a fresh scan; else answers 400/404. */
bool find_package(Response &res, const std::string &id, Found *out) {
  if (!rules::valid_file_id(id)) {
    fail(res, 400, "invalid_id", "Not a package id.");
    return false;
  }
  for (const Found &f : scan())
    if (rules::file_id(f.path) == id) {
      *out = f;
      return true;
    }
  fail(res, 404, "not_found", "No such package; reload the list.");
  return false;
}

void list_packages(Request &, Response &res) {
  cJSON *items = cJSON_CreateArray();
  for (const Found &f : scan())
    cJSON_AddItemToArray(items, item_json(f));
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "items", items);
  struct statvfs st {};
  if (statvfs("/data", &st) == 0)
    cJSON_AddNumberToObject(data, "free_bytes",
                            static_cast<double>(st.f_bavail) * static_cast<double>(st.f_frsize));
  ok(res, data);
}

void package_icon(Request &req, Response &res) {
  Found f;
  if (!find_package(res, req.params["id"], &f))
    return;
  const int fd = open(f.path.c_str(), O_RDONLY);
  std::vector<uint8_t> png;
  if (fd >= 0) {
    const pkg_meta::ReadAt read = pkg_meta::fd_reader(fd);
    png = pkg_meta::entry(read, pkg_meta::read_table(read), pkg_meta::kIcon,
                          pkg_meta::kMaxIcon);
    close(fd);
  }
  if (!pkg_meta::is_png(png)) {
    fail(res, 404, "not_found", "This package has no icon.");
    return;
  }
  res.content_type = "image/png";
  res.body.assign(png.begin(), png.end());
  res.headers.emplace_back("Cache-Control", "private, max-age=3600");
}

/* ---- install ---------------------------------------------------------------- */

void install_event(const std::string &id, const std::string &name, const char *state,
                   const char *error = nullptr) {
  cJSON *e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "id", id.c_str());
  cJSON_AddStringToObject(e, "name", name.c_str());
  cJSON_AddStringToObject(e, "state", state);
  if (error)
    cJSON_AddStringToObject(e, "error", error);
  sse_broadcast("install", onion_cjson::print_owned(e));
}

/* ShellUI's packages.install; *result = the system's code (0 = started,
   -1 = installer unreachable). False: *error is the bridge's code. */
bool run_install(const std::string &path, int *result, std::string *error) {
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "path", rules::shellui_path(path).c_str());
  std::string reply;
  if (!bridge_call("packages.install", onion_cjson::print_owned(args), reply,
                   kInstallTimeoutMs)) {
    *error = reply;
    return false;
  }
  onion_cjson::Root root(reply);
  const cJSON *code = onion_cjson::item(root.get(), "result");
  if (!cJSON_IsNumber(code)) {
    *error = "bad_reply";
    return false;
  }
  *result = code->valueint;
  return true;
}

void install(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  Found f;
  if (!find_package(res, onion_cjson::string_item(body.get(), "id", ""), &f))
    return;
  int result = 0;
  std::string error;
  if (!run_install(f.path, &result, &error)) {
    bridge_fail(res, error);
    return;
  }
  if (result == -1) {
    fail(res, 503, "installer_unavailable", "The console's installer could not be reached.");
    return;
  }
  if (result != 0) {
    char message[96];
    std::snprintf(message, sizeof(message),
                  "The console refused the package (error 0x%08X).",
                  static_cast<unsigned>(result));
    fail(res, 422, "install_failed", message);
    return;
  }
  cJSON *data = item_json(f);
  cJSON_AddStringToObject(data, "state", "started");
  install_event(rules::file_id(f.path), file_name(f.path), "started");
  ok(res, data, 202);
}

/* ---- upload ----------------------------------------------------------------- */

std::atomic<bool> large_upload{false}; /* one big upload at a time: disk */

bool enough_space(const std::string &folder, uint64_t size) {
  struct statvfs st {};
  if (statvfs(folder.c_str(), &st) != 0)
    return true; /* the write itself fails when it is full */
  return static_cast<uint64_t>(st.f_bavail) * st.f_frsize >= size + rules::kFreeSpaceMargin;
}

std::string header(const Request &req, const char *name) {
  const auto it = req.headers.find(name);
  return it == req.headers.end() ? std::string() : it->second;
}

/* A crash or power loss mid-upload leaves its hidden temp file; uploads run
   one at a time, so any found when one starts is stale. */
void remove_stale(const std::string &folder, const char *prefix) {
  DIR *dir = opendir(folder.c_str());
  if (!dir)
    return;
  while (const dirent *entry = readdir(dir))
    if (std::strncmp(entry->d_name, prefix, std::strlen(prefix)) == 0)
      (void)unlink((folder + "/" + entry->d_name).c_str());
  closedir(dir);
}

bool write_all(int fd, const uint8_t *data, size_t size) {
  for (size_t done = 0; done < size;) {
    const ssize_t n = write(fd, data + done, size - done);
    if (n <= 0)
      return false;
    done += static_cast<size_t>(n);
  }
  return true;
}

bool package_head(const uint8_t *bytes, size_t size) {
  return pkg_meta::has_magic(bytes, size);
}

void upload(Request &req, Response &res) {
  const std::string name = rules::package_name(header(req, "x-filename"));
  if (name.empty()) {
    fail(res, 400, "invalid_name", "X-Filename must be a .pkg file name.");
    return;
  }
  if (!make_folders(kPackageDir)) {
    fail(res, 500, "io", "The folder /data/pkg could not be made.");
    return;
  }
  bool replaced = false;
  if (!receive_large_file(req, res, kPackageDir, name, package_head, &replaced))
    return;
  changed("packages");
  const std::string path = std::string(kPackageDir) + "/" + name;
  struct stat st {};
  (void)stat(path.c_str(), &st);
  cJSON *data = item_json({path, static_cast<uint64_t>(st.st_size),
                           static_cast<long long>(st.st_mtime)});
  cJSON_AddBoolToObject(data, "replaced", replaced);
  ok(res, data, 201);
}

void delete_package(Request &req, Response &res) {
  Found f;
  if (!find_package(res, req.params["id"], &f))
    return;
  if (rules::location(f.path) != "internal") {
    fail(res, 409, "not_removable", "Packages on external drives are not deleted.");
    return;
  }
  if (unlink(f.path.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be deleted.");
    return;
  }
  changed("packages");
  ok(res, nullptr);
}

/* ---- download (install-url) --------------------------------------------------- */

struct Download {
  std::mutex mu; /* guards everything but cancel */
  uint32_t id = 0;
  bool running = false;
  std::string state = "idle"; /* downloading, installing, started, failed, cancelled */
  std::string url, name, package_id, error;
  uint64_t received = 0, total = 0;
  bool install = true;
  std::atomic<bool> cancel{false};
  bool no_space = false;     /* worker thread only */
  bool space_checked = false; /* worker thread only */
} download;

cJSON *download_json() { /* download.mu held */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "task", download.id);
  cJSON_AddStringToObject(o, "state", download.state.c_str());
  cJSON_AddStringToObject(o, "name", download.name.c_str());
  cJSON_AddNumberToObject(o, "received", static_cast<double>(download.received));
  if (download.total)
    cJSON_AddNumberToObject(o, "total", static_cast<double>(download.total));
  else
    cJSON_AddNullToObject(o, "total");
  if (!download.package_id.empty())
    cJSON_AddStringToObject(o, "id", download.package_id.c_str());
  if (!download.error.empty())
    cJSON_AddStringToObject(o, "error", download.error.c_str());
  return o;
}

void download_event() {
  std::string text;
  {
    std::lock_guard<std::mutex> lock(download.mu);
    text = onion_cjson::print_owned(download_json());
  }
  sse_broadcast("install", text);
}

void set_state(const char *state, const std::string &error = {}) {
  {
    std::lock_guard<std::mutex> lock(download.mu);
    download.state = state;
    download.error = error;
    if (std::strcmp(state, "downloading") && std::strcmp(state, "installing"))
      download.running = false;
  }
  download_event();
}

void on_progress(size_t received, size_t total, void *) {
  {
    std::lock_guard<std::mutex> lock(download.mu);
    download.received = received;
    download.total = total;
  }
  if (total && !download.space_checked) { /* once, when the size is known */
    download.space_checked = true;
    if (!enough_space(kPackageDir, total)) {
      download.no_space = true;
      download.cancel = true;
    }
  }
  download_event(); /* the transport calls this once per percent */
}

bool should_cancel(void *) { return download.cancel.load(); }

/* A free name in /data/pkg: @name, else "<stem>-2.pkg" ... "-99". */
std::string free_target(const std::string &name) {
  const std::string stem = name.substr(0, name.size() - 4);
  for (int n = 1; n < 100; ++n) {
    const std::string path = std::string(kPackageDir) + "/" +
                             (n == 1 ? name : stem + "-" + std::to_string(n) + ".pkg");
    struct stat st {};
    if (lstat(path.c_str(), &st) != 0)
      return path;
  }
  return {};
}

void *download_thread(void *) {
  std::string url, name;
  bool install_after = true;
  {
    std::lock_guard<std::mutex> lock(download.mu);
    url = download.url;
    name = download.name;
    install_after = download.install;
  }
  download.no_space = false;
  download.space_checked = false;
  const std::string temp = std::string(kPackageDir) + "/" + kDownloadTemp;
  const int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    set_state("failed", "io");
    return nullptr;
  }
  uint8_t head[4] = {};
  uint64_t written = 0;
  onion::cheats::sync::HttpRequest request;
  request.url = url.c_str();
  request.timeout_ms = 0; /* big files: no total limit, cancel instead */
  request.on_progress = on_progress;
  request.should_cancel = should_cancel;
  onion::cheats::sync::Ps5HttpTransport transport;
  SyncStatus status = transport.perform(request, [&](const void *data, size_t size) {
    const auto *bytes = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < size && written + i < sizeof(head); ++i)
      head[written + i] = bytes[i];
    if (written < sizeof(head) && written + size >= sizeof(head) &&
        !pkg_meta::has_magic(head, sizeof(head)))
      return SyncStatus::Rejected; /* not a package: stop before saving more */
    if (!write_all(fd, bytes, size))
      return errno == ENOSPC ? SyncStatus::NoSpace : SyncStatus::Io;
    written += size;
    return SyncStatus::Ok;
  });
  if (status == SyncStatus::Ok && written < sizeof(head))
    status = SyncStatus::Rejected;
  if (status == SyncStatus::Ok && fsync(fd) != 0)
    status = SyncStatus::Io;
  close(fd);
  const std::string target = status == SyncStatus::Ok ? free_target(name) : std::string();
  if (status != SyncStatus::Ok || target.empty() || rename(temp.c_str(), target.c_str()) != 0) {
    (void)unlink(temp.c_str());
    const bool cancelled = status == SyncStatus::Cancelled && !download.no_space;
    set_state(cancelled ? "cancelled" : "failed",
              download.no_space ? "no_space"
              : status == SyncStatus::Rejected ? "not_pkg"
              : cancelled ? ""
              : status == SyncStatus::Ok ? "io"
                                         : onion::cheats::sync::sync_status_name(status));
    return nullptr;
  }
  changed("packages");
  {
    std::lock_guard<std::mutex> lock(download.mu);
    download.name = file_name(target);
    download.package_id = rules::file_id(target);
    download.received = written;
  }
  if (!install_after) {
    set_state("downloaded");
    return nullptr;
  }
  set_state("installing");
  int result = 0;
  std::string error;
  if (!run_install(target, &result, &error)) {
    set_state("failed", error);
  } else if (result != 0) {
    char code[32];
    std::snprintf(code, sizeof(code), "0x%08X", static_cast<unsigned>(result));
    set_state("failed", result == -1 ? "installer_unavailable" : code);
  } else {
    set_state("started");
  }
  return nullptr;
}

void install_url(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string url = onion_cjson::string_item(body.get(), "url", "");
  if (!rules::url_allowed(url)) {
    fail(res, 400, "invalid_url", "Send {\"url\": \"https://...\"} (http or https).");
    return;
  }
  if (!make_folders(kPackageDir)) {
    fail(res, 500, "io", "The folder /data/pkg could not be made.");
    return;
  }
  cJSON *data = nullptr;
  {
    std::lock_guard<std::mutex> lock(download.mu);
    if (download.running) {
      fail(res, 409, "busy", "Another download runs; cancel it or wait.");
      return;
    }
    download.running = true;
    ++download.id;
    download.state = "downloading";
    download.url = url;
    download.name = rules::url_package_name(url);
    download.package_id.clear();
    download.error.clear();
    download.received = download.total = 0;
    download.install = onion_cjson::bool_item(body.get(), "install", true);
    download.cancel = false;
    data = download_json();
  }
  pthread_t thread;
  if (pthread_create(&thread, nullptr, download_thread, nullptr) != 0) {
    cJSON_Delete(data);
    std::lock_guard<std::mutex> lock(download.mu);
    download.running = false;
    download.state = "failed";
    fail(res, 500, "thread_failed", "The download could not be started.");
    return;
  }
  pthread_detach(thread);
  download_event();
  ok(res, data, 202);
}

void task_status(Request &req, Response &res) {
  uint32_t current = 0;
  {
    std::lock_guard<std::mutex> lock(download.mu);
    current = download.id;
  }
  uint32_t id = 0;
  if (!task_param(req, res, current, &id))
    return;
  std::lock_guard<std::mutex> lock(download.mu);
  ok(res, download_json());
}

void task_cancel(Request &req, Response &res) {
  uint32_t current = 0;
  {
    std::lock_guard<std::mutex> lock(download.mu);
    current = download.id;
  }
  uint32_t id = 0;
  if (!task_param(req, res, current, &id))
    return;
  std::lock_guard<std::mutex> lock(download.mu);
  if (download.state != "downloading") {
    fail(res, 409, "not_running", "The download is not running.");
    return;
  }
  download.cancel = true;
  ok(res, download_json(), 202);
}

} // namespace

bool make_folders(const std::string &path) {
  for (size_t at = 1; at != std::string::npos;) {
    at = path.find('/', at + 1);
    const std::string part = path.substr(0, at);
    if (mkdir(part.c_str(), 0777) != 0 && errno != EEXIST)
      return false;
  }
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool receive_large_file(Request &req, Response &res, const std::string &folder,
                        const std::string &name,
                        bool (*head_ok)(const uint8_t *, size_t), bool *replaced,
                        const char *bad_head) {
  const std::string target = folder + "/" + name;
  struct stat st {};
  *replaced = lstat(target.c_str(), &st) == 0;
  const std::string replace = header(req, "x-replace");
  if (*replaced && (replace != "1" && replace != "true")) {
    fail(res, 409, "exists", "A file with this name exists; send X-Replace: 1.");
    return false;
  }
  if (*replaced && !S_ISREG(st.st_mode)) {
    fail(res, 409, "exists", "This name is taken by something that is not a file.");
    return false;
  }
  if (req.content_length < 4) {
    fail(res, 400, "invalid_size", "The file is too small.");
    return false;
  }
  if (large_upload.exchange(true)) {
    fail(res, 409, "busy", "Another upload is running.");
    return false;
  }
  struct Slot { /* frees the slot and the temp file on every way out */
    std::string temp;
    ~Slot() {
      if (!temp.empty())
        (void)unlink(temp.c_str());
      large_upload = false;
    }
  } slot;
  remove_stale(folder, ".upload-");
  const uint64_t size = static_cast<uint64_t>(req.content_length);
  if (!enough_space(folder, size)) {
    fail(res, 507, "no_space", "Not enough free space on the console (1 GiB stays free).");
    return false;
  }
  slot.temp = folder + "/.upload-" + name + ".part";
  const int fd = open(slot.temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    slot.temp.clear();
    fail(res, 500, "io", "No temporary file could be made.");
    return false;
  }
  std::vector<uint8_t> buf(1024 * 1024);
  uint64_t received = 0;
  bool good = true;
  while (good && received < size) {
    size_t filled = 0; /* fill the buffer: fewer, bigger writes */
    while (filled < buf.size() && received + filled < size) {
      const uint64_t left = size - received - filled;
      const size_t want = left < buf.size() - filled ? static_cast<size_t>(left)
                                                     : buf.size() - filled;
      size_t got = 0;
      if (!read_body(req, buf.data() + filled, want, &got) || got == 0) {
        fail(res, 400, "incomplete", "The upload ended early.");
        good = false;
        break;
      }
      filled += got;
    }
    if (!good)
      break;
    if (received == 0 && head_ok && (filled < 4 || !head_ok(buf.data(), filled))) {
      if (bad_head)
        fail(res, 415, "bad_type", bad_head);
      else
        fail(res, 415, "not_pkg", "This is not a PS4 or PS5 package.");
      good = false;
      break;
    }
    if (!write_all(fd, buf.data(), filled)) {
      if (errno == ENOSPC)
        fail(res, 507, "no_space", "The console ran out of space.");
      else
        fail(res, 500, "io", "The file could not be written.");
      good = false;
      break;
    }
    received += filled;
  }
  const bool synced = good && fsync(fd) == 0;
  close(fd);
  if (!good)
    return false;
  if (!synced || rename(slot.temp.c_str(), target.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be saved.");
    return false;
  }
  slot.temp.clear();
  return true;
}

void register_packages() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  /* what a crash or power loss mid-transfer left behind (nothing runs yet) */
  remove_stale(kPackageDir, ".upload-");
  (void)unlink((std::string(kPackageDir) + "/" + kDownloadTemp).c_str());
  route(Method::Get, "/api/v1/packages", Authed, list_packages);
  route(Method::Get, "/api/v1/packages/{id}/icon", Authed, package_icon);
  route(Method::Post, "/api/v1/packages/upload", kDanger | Streamed | Large, upload);
  route(Method::Post, "/api/v1/packages/install", kDanger, install);
  route(Method::Post, "/api/v1/packages/install-url", kDanger, install_url);
  route(Method::Get, "/api/v1/packages/tasks/{id}", Authed, task_status);
  route(Method::Delete, "/api/v1/packages/tasks/{id}", Authed | Mutating, task_cancel);
  route(Method::Delete, "/api/v1/packages/{id}", kDanger, delete_package);
}

} // namespace web::api
