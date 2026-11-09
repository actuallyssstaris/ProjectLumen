/* /api/v1/saves: every user's PS4 and PS5 save games, backups of them as
   zips under /data/AniketosHEN/saves/<stamp>/<user>/<TITLE>.zip, download
   and upload of those zips, and restoring one (docs/remote-api.md, notes
   R-saves.md). Saves are sealed images (sdimg_*, PS4 also <slot>.bin) that
   open only on this console for the account that made them, so a backup
   goes back to the same user here. Writes only into a title's own save
   folder (restore) and the backup folder; never the save database or the
   meta folders; nothing of a game that runs. Names from the web are checked
   by remote_saves before they become paths. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/saves_archive.hpp"
#include "remote_apps.hpp"
#include "remote_saves.hpp"

#include <onion/distribution.h>
#include <onion/version.h>

extern "C" {
#include <sha256.h>
int sceUserServiceGetLoginUserIdList(int32_t *list);
int sceUserServiceGetUserName(int user_id, char *name, size_t size);
}

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace web::api {
namespace {

namespace rs = remote_saves;

constexpr const char *kRoot = ONION_DIST_DATA_ROOT "/saves";
constexpr const char *kHome = "/user/home";

struct File {
  std::string name;
  uint64_t size = 0;
  time_t mtime = 0;
};

/* A user's save folder of a title: PS5 first, then PS4; "" when none. */
std::string save_dir(const std::string &user, const std::string &title, bool *ps4) {
  struct stat st {};
  for (const bool four : {false, true}) {
    const std::string dir = std::string(kHome) + "/" + user +
                            (four ? "/savedata/" : "/savedata_prospero/") + title;
    if (lstat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
      *ps4 = four;
      return dir;
    }
  }
  return {};
}

/* The save files of @dir (rs::file_kind), regular files only. */
std::vector<File> save_files(const std::string &dir, bool ps4) {
  std::vector<File> out;
  DIR *d = opendir(dir.c_str());
  if (!d)
    return out;
  while (const dirent *e = readdir(d)) {
    if (rs::file_kind(e->d_name, ps4) == rs::Kind::None)
      continue;
    struct stat st {};
    if (lstat((dir + "/" + e->d_name).c_str(), &st) == 0 && S_ISREG(st.st_mode))
      out.push_back({e->d_name, static_cast<uint64_t>(st.st_size), st.st_mtime});
  }
  closedir(d);
  std::sort(out.begin(), out.end(), [](const File &a, const File &b) { return a.name < b.name; });
  return out;
}

std::vector<std::string> list_names(const std::string &dir, bool (*valid)(std::string_view)) {
  std::vector<std::string> out;
  DIR *d = opendir(dir.c_str());
  if (!d)
    return out;
  while (const dirent *e = readdir(d))
    if (valid(e->d_name))
      out.emplace_back(e->d_name);
  closedir(d);
  std::sort(out.begin(), out.end());
  return out;
}

std::vector<std::string> users() { return list_names(kHome, rs::valid_user); }

bool read_small(const std::string &path, size_t max, std::string *out) {
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return false;
  out->assign(max, '\0');
  const ssize_t n = read(fd, out->data(), max);
  close(fd);
  if (n <= 0)
    return false;
  out->resize(static_cast<size_t>(n));
  return true;
}

/* A PS5 slot's own text: the system's copy of its param (sce_bu_<slot>.sfo). */
Json slot_param(const std::string &user, const std::string &title, const std::string &slot) {
  std::string text;
  const std::string path = std::string(kHome) + "/" + user + "/savedata_prospero_meta/user/" +
                           title + "/sce_bu_" + slot + ".sfo";
  return json(read_small(path, 64 * 1024, &text) ? remote_apps::sfo_json(text) : nullptr);
}

std::string title_name(const std::string &title, const cJSON *any_param) {
  remote_apps::Meta meta;
  if (title_meta(title, &meta) && !meta.title.empty())
    return meta.title;
  const char *main = onion_cjson::string_item(any_param, "MAINTITLE", "");
  return main[0] ? main : title;
}

/* Which console made a backup: 16 hex digits of a salted SHA-256 of the
   OpenPSID, not the id itself; "" when it cannot be read. */
std::string console_tag() {
  static const std::string tag = [] {
    unsigned char psid[16] = {};
    size_t size = sizeof(psid);
    if (sysctlbyname("machdep.openpsid", psid, &size, nullptr, 0) != 0 || size != sizeof(psid))
      return std::string();
    SHA256_CTX ctx;
    sha256_init(&ctx);
    static const char kSalt[] = "aniketos-save:";
    sha256_update(&ctx, reinterpret_cast<const uint8_t *>(kSalt), sizeof(kSalt) - 1);
    sha256_update(&ctx, psid, sizeof(psid));
    uint8_t digest[32];
    sha256_final(&ctx, digest);
    char hex[17];
    for (int i = 0; i < 8; ++i)
      std::snprintf(hex + i * 2, 3, "%02x", digest[i]);
    return std::string(hex, 16);
  }();
  return tag;
}

uint64_t free_bytes(const char *path) {
  struct statvfs st {};
  return statvfs(path, &st) == 0 ? static_cast<uint64_t>(st.f_bavail) * st.f_frsize : 0;
}

std::string zip_path(const std::string &stamp, const std::string &user, const std::string &title) {
  return std::string(kRoot) + "/" + stamp + "/" + user + "/" + title + ".zip";
}

/* Removes @path's zip and its emptied user and stamp folders. */
void remove_backup(const std::string &path) {
  (void)unlink(path.c_str());
  std::string dir = path.substr(0, path.rfind('/'));
  for (int i = 0; i < 2 && rmdir(dir.c_str()) == 0; ++i)
    dir = dir.substr(0, dir.rfind('/'));
}

/* ---- the one job: backups or a restore, SSE `saves` ------------------------ */

struct Work {
  std::string user, title;
  uint64_t size = 0;
};

struct JobState {
  std::mutex mu; /* guards everything below */
  bool running = false;
  unsigned id = 0;
  std::string kind, state = "idle", error, user, title, stamp, auto_backup;
  uint64_t done = 0, total = 0, base = 0;
  size_t titles_done = 0, titles_total = 0;
  std::vector<std::string> made, skipped;
  time_t sent = 0;
  /* the restore's request */
  std::string zip;
  bool ps4 = false;
};
JobState job;

/* Caller holds job.mu. */
cJSON *job_json() {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "job", job.id);
  cJSON_AddStringToObject(o, "kind", job.kind.c_str());
  cJSON_AddStringToObject(o, "state", job.state.c_str());
  cJSON_AddBoolToObject(o, "finished", !job.running);
  cJSON_AddNumberToObject(o, "done", static_cast<double>(job.done));
  cJSON_AddNumberToObject(o, "total", static_cast<double>(job.total));
  cJSON_AddNumberToObject(o, "titles_done", static_cast<double>(job.titles_done));
  cJSON_AddNumberToObject(o, "titles_total", static_cast<double>(job.titles_total));
  cJSON_AddStringToObject(o, "user", job.user.c_str());
  cJSON_AddStringToObject(o, "title_id", job.title.c_str());
  cJSON_AddStringToObject(o, "stamp", job.stamp.c_str());
  if (!job.error.empty())
    cJSON_AddStringToObject(o, "error", job.error.c_str());
  if (!job.auto_backup.empty())
    cJSON_AddStringToObject(o, "auto_backup", job.auto_backup.c_str());
  cJSON *made = cJSON_AddArrayToObject(o, "made");
  for (const std::string &m : job.made)
    cJSON_AddItemToArray(made, cJSON_CreateString(m.c_str()));
  cJSON *skipped = cJSON_AddArrayToObject(o, "skipped");
  for (const std::string &s : job.skipped)
    cJSON_AddItemToArray(skipped, cJSON_CreateString(s.c_str()));
  return o;
}

void send_job(bool force) {
  std::string text;
  {
    std::lock_guard<std::mutex> g(job.mu);
    const time_t now = time(nullptr);
    if (!force && now == job.sent)
      return; /* about once a second while bytes move */
    job.sent = now;
    text = onion_cjson::print_owned(job_json());
  }
  sse_broadcast("saves", text);
}

void progress(uint64_t done, void *) {
  {
    std::lock_guard<std::mutex> g(job.mu);
    job.done = job.base + done;
  }
  send_job(false);
}

void finish(const std::string &error) {
  {
    std::lock_guard<std::mutex> g(job.mu);
    job.running = false;
    job.state = error.empty() ? "ok" : "error";
    job.error = error;
  }
  send_job(true);
  changed("saves");
}

std::string manifest_for(const std::string &user, const std::string &title, bool ps4,
                         const std::string &name, size_t files, uint64_t bytes) {
  cJSON *m = cJSON_CreateObject();
  cJSON_AddNumberToObject(m, "format", 1);
  cJSON_AddStringToObject(m, "title_id", title.c_str());
  cJSON_AddStringToObject(m, "name", name.c_str());
  cJSON_AddStringToObject(m, "platform", ps4 ? "ps4" : "ps5");
  cJSON_AddStringToObject(m, "user", user.c_str());
  cJSON_AddStringToObject(m, "console", console_tag().c_str());
  cJSON_AddNumberToObject(m, "created", static_cast<double>(time(nullptr)));
  cJSON_AddNumberToObject(m, "files", static_cast<double>(files));
  cJSON_AddNumberToObject(m, "bytes", static_cast<double>(bytes));
  cJSON_AddStringToObject(m, "made_by", "AniketosHEN " ONIONHEN_VERSION);
  return onion_cjson::print_owned(m);
}

/* One title into <stamp>/<user>/<title>.zip; "" or the error. */
std::string backup_one(const std::string &stamp, const std::string &user, const std::string &title) {
  bool ps4 = false;
  const std::string dir = save_dir(user, title, &ps4);
  const std::vector<File> files = dir.empty() ? std::vector<File>() : save_files(dir, ps4);
  if (files.empty())
    return "This user has no save of " + title + ".";
  uint64_t bytes = 0;
  std::vector<std::string> names;
  for (const File &f : files) {
    bytes += f.size;
    names.push_back(f.name);
  }
  if (free_bytes("/data") < bytes + rs::kFreeMargin)
    return "Not enough free space on the console for the backup.";
  const std::string folder = std::string(kRoot) + "/" + stamp + "/" + user;
  if (!make_folders(folder))
    return "The backup folder could not be made.";
  Json param = json(nullptr);
  for (const File &f : files) { /* any slot's param names the game */
    std::string slot;
    if (!ps4 && rs::file_kind(f.name, false, &slot) == rs::Kind::Image &&
        (param = slot_param(user, title, slot)))
      break;
  }
  const std::string manifest =
      manifest_for(user, title, ps4, title_name(title, param.get()), names.size(), bytes);
  std::string error;
  if (!saves::write_zip(folder + "/" + title + ".zip", dir, title, names, manifest, progress,
                        nullptr, &error)) {
    remove_backup(folder + "/" + title + ".zip");
    return error;
  }
  return {};
}

void *backup_thread(void *arg) {
  std::unique_ptr<std::vector<Work>> todo(static_cast<std::vector<Work> *>(arg));
  std::string stamp, error;
  {
    std::lock_guard<std::mutex> g(job.mu);
    stamp = job.stamp;
  }
  const std::string running = running_title();
  for (const Work &w : *todo) {
    {
      std::lock_guard<std::mutex> g(job.mu);
      job.user = w.user;
      job.title = w.title;
    }
    if (w.title == running) { /* it may be writing its save right now */
      std::lock_guard<std::mutex> g(job.mu);
      job.skipped.push_back(w.user + "/" + w.title);
      job.total -= w.size;
      ++job.titles_done;
      continue;
    }
    send_job(true);
    error = backup_one(stamp, w.user, w.title);
    if (!error.empty())
      break;
    std::lock_guard<std::mutex> g(job.mu);
    job.made.push_back(stamp + "/" + w.user + "/" + w.title);
    ++job.titles_done;
    job.base = job.done;
  }
  finish(error);
  return nullptr;
}

/* Restore: the current save into a -auto backup, the zip unpacked next to the
   save folder, then each file renamed over its namesake. */
std::string restore_run(const std::string &zip, const std::string &user, const std::string &title,
                        bool ps4) {
  const std::string stamp = rs::make_stamp(time(nullptr), "-auto");
  std::string error = backup_one(stamp, user, title);
  if (!error.empty())
    return "Nothing changed: the current save could not be backed up first (" + error + ")";
  const std::string auto_id = stamp + "/" + user + "/" + title;
  {
    std::lock_guard<std::mutex> g(job.mu);
    job.auto_backup = auto_id;
    job.base = job.done;
  }
  bool four = false;
  const std::string dir = save_dir(user, title, &four);
  if (dir.empty() || four != ps4)
    return "Nothing changed: the game's save folder is gone.";
  const std::string temp = dir.substr(0, dir.rfind('/')) + "/.aniketos-restore-" + title;
  for (const File &f : save_files(temp, true)) /* a crash mid-restore left these */
    (void)unlink((temp + "/" + f.name).c_str());
  (void)rmdir(temp.c_str());
  if (mkdir(temp.c_str(), 0700) != 0)
    return "Nothing changed: no room to unpack the backup next to the save.";
  std::vector<std::string> names;
  const bool unpacked = saves::extract_zip(zip, title, ps4, temp, progress, nullptr, &names, &error);
  if (unpacked && running_title() == title)
    error = "The game started; nothing was changed.";
  if (!unpacked || !error.empty()) {
    for (const std::string &n : names)
      (void)unlink((temp + "/" + n).c_str());
    (void)rmdir(temp.c_str());
    return unpacked ? error : "Nothing changed: " + error;
  }
  struct stat owner {};
  (void)stat(dir.c_str(), &owner);
  size_t moved = 0;
  for (const std::string &n : names) {
    const std::string from = temp + "/" + n, to = dir + "/" + n;
    (void)chmod(from.c_str(), 0600);
    (void)chown(from.c_str(), owner.st_uid, owner.st_gid);
    if (rename(from.c_str(), to.c_str()) != 0)
      break;
    ++moved;
  }
  for (const std::string &n : names)
    (void)unlink((temp + "/" + n).c_str());
  (void)rmdir(temp.c_str());
  if (moved != names.size())
    return "Only part of the backup went in. Restore the automatic backup " + auto_id +
           " to go back to the save from before.";
  return {};
}

void *restore_thread(void *) {
  std::string zip, user, title;
  bool ps4 = false;
  {
    std::lock_guard<std::mutex> g(job.mu);
    zip = job.zip;
    user = job.user;
    title = job.title;
    ps4 = job.ps4;
  }
  finish(restore_run(zip, user, title, ps4));
  return nullptr;
}

/* Takes the job slot for @kind or answers 409 busy. */
bool start_job(Response &res, const char *kind, uint64_t total, size_t titles,
               const std::string &stamp) {
  std::lock_guard<std::mutex> g(job.mu);
  if (job.running) {
    fail(res, 409, "busy", "Another save backup or restore is running.");
    return false;
  }
  job.running = true;
  ++job.id;
  job.kind = kind;
  job.state = "running";
  job.error.clear();
  job.auto_backup.clear();
  job.made.clear();
  job.skipped.clear();
  job.done = job.base = 0;
  job.total = total;
  job.titles_done = 0;
  job.titles_total = titles;
  job.stamp = stamp;
  job.sent = 0;
  return true;
}

bool spawn(Response &res, void *(*fn)(void *), void *arg) {
  pthread_t thread;
  if (pthread_create(&thread, nullptr, fn, arg) != 0) {
    finish("No worker thread could be started.");
    fail(res, 500, "thread", "No worker thread could be started.");
    return false;
  }
  pthread_detach(thread);
  return true;
}

/* ---- handlers ------------------------------------------------------------ */

bool user_param(const Request &req, Response &res, std::string *user) {
  if (!text_param(req, res, "user", user, 16))
    return false;
  struct stat st {};
  if (rs::valid_user(*user) && stat((std::string(kHome) + "/" + *user).c_str(), &st) == 0)
    return true;
  fail(res, 404, "no_user", "There is no such user on this console.");
  return false;
}

bool title_param(const Request &req, Response &res, std::string *title) {
  if (!text_param(req, res, "title", title, 16))
    return false;
  if (remote_apps::valid_title_id(*title))
    return true;
  fail(res, 400, "invalid_id", "A title id looks like PPSA01234 or CUSA01234.");
  return false;
}

/* {stamp}/{user}/{title} of an existing backup zip. */
bool backup_param(const Request &req, Response &res, std::string *stamp, std::string *user,
                  std::string *title, std::string *path) {
  if (!text_param(req, res, "stamp", stamp, 32) || !text_param(req, res, "user", user, 16) ||
      !title_param(req, res, title))
    return false;
  struct stat st {};
  if (rs::valid_stamp(*stamp) && rs::valid_user(*user) &&
      stat((*path = zip_path(*stamp, *user, *title)).c_str(), &st) == 0 && S_ISREG(st.st_mode))
    return true;
  fail(res, 404, "not_found", "There is no such backup.");
  return false;
}

void list_saves(Request &req, Response &res) {
  Response quiet;
  const bool names = identity_allowed(req, quiet); /* account names are identity */
  int32_t login[4] = {-1, -1, -1, -1};
  if (sceUserServiceGetLoginUserIdList(login) != 0)
    login[0] = login[1] = login[2] = login[3] = -1;
  const std::string running = running_title();
  cJSON *data = cJSON_CreateObject();
  cJSON *us = cJSON_AddArrayToObject(data, "users");
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const std::string &u : users()) {
    const int id = static_cast<int>(std::strtoul(u.c_str(), nullptr, 16));
    cJSON *uo = cJSON_CreateObject();
    cJSON_AddStringToObject(uo, "id", u.c_str());
    char name[64] = {};
    if (names && sceUserServiceGetUserName(id, name, sizeof(name)) == 0 && name[0])
      cJSON_AddStringToObject(uo, "name", name);
    else
      cJSON_AddNullToObject(uo, "name");
    cJSON_AddBoolToObject(uo, "signed_in", std::find(login, login + 4, id) != login + 4);
    cJSON_AddItemToArray(us, uo);
    for (const bool ps4 : {false, true}) {
      const std::string base = std::string(kHome) + "/" + u + (ps4 ? "/savedata" : "/savedata_prospero");
      for (const std::string &title : list_names(base, remote_apps::valid_title_id)) {
        bool four = false;
        if (save_dir(u, title, &four) != base + "/" + title)
          continue; /* listed once, as the folder that wins */
        const std::vector<File> files = save_files(base + "/" + title, ps4);
        if (files.empty())
          continue;
        cJSON *it = cJSON_CreateObject();
        cJSON *slots = cJSON_CreateArray();
        uint64_t size = 0;
        time_t modified = 0;
        Json any = json(nullptr);
        for (const File &f : files) {
          size += f.size;
          modified = std::max(modified, f.mtime);
          std::string slot;
          if (rs::file_kind(f.name, ps4, &slot) != rs::Kind::Image || rs::backup_copy(slot))
            continue;
          cJSON *so = cJSON_CreateObject();
          cJSON_AddStringToObject(so, "name", slot.c_str());
          Json param = ps4 ? json(nullptr) : slot_param(u, title, slot);
          cJSON_AddStringToObject(so, "subtitle", onion_cjson::string_item(param.get(), "SUBTITLE", ""));
          cJSON_AddStringToObject(so, "detail", onion_cjson::string_item(param.get(), "DETAIL", ""));
          cJSON_AddNumberToObject(so, "size", static_cast<double>(f.size));
          cJSON_AddNumberToObject(so, "modified", static_cast<double>(f.mtime));
          cJSON_AddItemToArray(slots, so);
          if (!any && param)
            any = std::move(param);
        }
        cJSON_AddStringToObject(it, "user", u.c_str());
        cJSON_AddStringToObject(it, "title_id", title.c_str());
        cJSON_AddStringToObject(it, "name", title_name(title, any.get()).c_str());
        cJSON_AddStringToObject(it, "platform", ps4 ? "ps4" : "ps5");
        cJSON_AddStringToObject(it, "icon", ("/api/v1/apps/" + title + "/icon").c_str());
        cJSON_AddNumberToObject(it, "size", static_cast<double>(size));
        cJSON_AddNumberToObject(it, "modified", static_cast<double>(modified));
        cJSON_AddNumberToObject(it, "files", static_cast<double>(files.size()));
        cJSON_AddBoolToObject(it, "running", title == running);
        cJSON_AddItemToObject(it, "slots", slots);
        cJSON_AddItemToArray(items, it);
      }
    }
  }
  if (running.empty())
    cJSON_AddNullToObject(data, "running");
  else
    cJSON_AddStringToObject(data, "running", running.c_str());
  cJSON_AddNumberToObject(data, "free_bytes", static_cast<double>(free_bytes("/data")));
  cJSON_AddStringToObject(data, "folder", kRoot);
  ok(res, data);
}

void list_backups(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  std::vector<std::string> stamps = list_names(kRoot, rs::valid_stamp);
  std::reverse(stamps.begin(), stamps.end()); /* newest first */
  for (const std::string &stamp : stamps)
    for (const std::string &u : list_names(std::string(kRoot) + "/" + stamp, rs::valid_user)) {
      DIR *d = opendir((std::string(kRoot) + "/" + stamp + "/" + u).c_str());
      if (!d)
        continue;
      while (const dirent *e = readdir(d)) {
        const std::string file = e->d_name;
        if (file.size() != 13 || file.compare(9, 4, ".zip") != 0 ||
            !remote_apps::valid_title_id(file.substr(0, 9)))
          continue;
        const std::string title = file.substr(0, 9);
        struct stat st {};
        if (stat(zip_path(stamp, u, title).c_str(), &st) != 0 || !S_ISREG(st.st_mode))
          continue;
        cJSON *it = cJSON_CreateObject();
        cJSON_AddStringToObject(it, "id", (stamp + "/" + u + "/" + title).c_str());
        cJSON_AddStringToObject(it, "stamp", stamp.c_str());
        cJSON_AddStringToObject(it, "kind", stamp.size() == 17 ? "backup" : stamp.substr(18).c_str());
        cJSON_AddStringToObject(it, "user", u.c_str());
        cJSON_AddStringToObject(it, "title_id", title.c_str());
        cJSON_AddStringToObject(it, "name", title_name(title, nullptr).c_str());
        cJSON_AddNumberToObject(it, "size", static_cast<double>(st.st_size));
        cJSON_AddNumberToObject(it, "created", static_cast<double>(st.st_mtime));
        cJSON_AddItemToArray(items, it);
      }
      closedir(d);
    }
  cJSON_AddNumberToObject(data, "free_bytes", static_cast<double>(free_bytes("/data")));
  cJSON_AddStringToObject(data, "folder", kRoot);
  ok(res, data);
}

void get_job(Request &, Response &res) {
  std::lock_guard<std::mutex> g(job.mu);
  ok(res, job_json());
}

/* Body {} = every user's saves, {"user"} = that user's, {"user","title_id"} = one. */
void start_backup(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const char *user = onion_cjson::string_item(body.get(), "user", "");
  const char *title = onion_cjson::string_item(body.get(), "title_id", "");
  if ((user[0] && !rs::valid_user(user)) || (title[0] && (!user[0] || !remote_apps::valid_title_id(title)))) {
    fail(res, 400, "bad_request", "Give a user, or a user and a title_id, or nothing for all.");
    return;
  }
  auto todo = std::make_unique<std::vector<Work>>();
  uint64_t total = 0;
  for (const std::string &u : users()) {
    if (user[0] && u != user)
      continue;
    for (const bool ps4 : {false, true}) {
      const std::string base = std::string(kHome) + "/" + u + (ps4 ? "/savedata" : "/savedata_prospero");
      for (const std::string &t : list_names(base, remote_apps::valid_title_id)) {
        bool four = false;
        if ((title[0] && t != title) || save_dir(u, t, &four) != base + "/" + t)
          continue;
        uint64_t size = 0;
        for (const File &f : save_files(base + "/" + t, ps4))
          size += f.size;
        if (!size)
          continue;
        total += size;
        todo->push_back({u, t, size});
      }
    }
  }
  if (todo->empty()) {
    fail(res, 404, "not_found", title[0] ? "This user has no save of that game." : "There are no saves to back up.");
    return;
  }
  if (title[0] && running_title() == title) {
    fail(res, 409, "game_running", "Close the game first: it may be writing its save right now.");
    return;
  }
  if (free_bytes("/data") < total + rs::kFreeMargin) {
    fail(res, 507, "no_space", "Not enough free space on the console for this backup.");
    return;
  }
  const std::string stamp = rs::make_stamp(time(nullptr));
  if (!start_job(res, "backup", total, todo->size(), stamp))
    return;
  if (!spawn(res, backup_thread, todo.get()))
    return;
  todo.release();
  std::lock_guard<std::mutex> g(job.mu);
  ok(res, job_json(), 202);
}

void restore(Request &req, Response &res) {
  std::string stamp, user, title, path;
  if (!backup_param(req, res, &stamp, &user, &title, &path))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const bool force = cJSON_IsTrue(onion_cjson::item(body.get(), "force"));
  bool ps4 = false;
  if (save_dir(user, title, &ps4).empty()) {
    fail(res, 409, "no_save", "This user has no save of the game yet. Start the game once as this user and save, then restore.");
    return;
  }
  if (running_title() == title) {
    fail(res, 409, "game_running", "Close the game first: it may be writing its save right now.");
    return;
  }
  rs::Plan plan;
  std::string manifest, error;
  if (!saves::check_zip(path, title, ps4, &plan, &manifest, &error)) {
    fail(res, 422, "bad_zip", error.c_str());
    return;
  }
  Json m = json(onion_cjson::parse_exact(manifest.data(), manifest.size()));
  const std::string refusal = rs::restore_refusal(onion_cjson::string_item(m.get(), "user", ""),
                                                  onion_cjson::string_item(m.get(), "console", ""),
                                                  user, console_tag(), force);
  if (refusal == "other_console") {
    fail(res, 409, "other_console", "This backup was made on another PS5. Save images open only on the console that made them.");
    return;
  }
  if (refusal == "other_user") {
    fail(res, 409, "other_user", "This backup belongs to another user. Save images open only for the account that made them.");
    return;
  }
  if (refusal == "unverified") {
    fail(res, 409, "unverified", "This zip does not say which console and user made it. Send force to restore it anyway (the current save is backed up first).");
    return;
  }
  uint64_t current = 0; /* backed up first */
  for (const File &f : save_files(save_dir(user, title, &ps4), ps4))
    current += f.size;
  if (free_bytes(kHome) < current + plan.total + rs::kFreeMargin) {
    fail(res, 507, "no_space", "Not enough free space on the console to restore this backup.");
    return;
  }
  if (!start_job(res, "restore", current + plan.total, 1, stamp))
    return;
  {
    std::lock_guard<std::mutex> g(job.mu);
    job.zip = path;
    job.user = user;
    job.title = title;
    job.ps4 = ps4;
  }
  if (!spawn(res, restore_thread, nullptr))
    return;
  std::lock_guard<std::mutex> g(job.mu);
  ok(res, job_json(), 202);
}

void download(Request &req, Response &res) {
  std::string stamp, user, title, path;
  if (!backup_param(req, res, &stamp, &user, &title, &path))
    return;
  const int fd = open(path.c_str(), O_RDONLY);
  struct stat st {};
  if (fd < 0 || fstat(fd, &st) != 0) {
    if (fd >= 0)
      close(fd);
    fail(res, 404, "not_found", "There is no such backup.");
    return;
  }
  res.content_type = "application/zip";
  res.headers.emplace_back("Content-Disposition", "attachment; filename=\"" + title + "_" +
                                                      stamp + ".zip\"");
  res.headers.emplace_back("Cache-Control", "no-store");
  res.file_fd = fd;
  res.file_length = st.st_size;
}

void delete_backup(Request &req, Response &res) {
  std::string stamp, user, title, path;
  if (!backup_param(req, res, &stamp, &user, &title, &path))
    return;
  {
    std::lock_guard<std::mutex> g(job.mu);
    if (job.running && job.zip == path) {
      fail(res, 409, "busy", "This backup is being restored right now.");
      return;
    }
  }
  remove_backup(path);
  changed("saves");
  ok(res, nullptr);
}

bool zip_head(const uint8_t *b, size_t n) { return n >= 4 && std::memcmp(b, "PK\x03\x04", 4) == 0; }

/* A .zip from a browser becomes a backup of that user's game (-upload). */
void upload(Request &req, Response &res) {
  std::string user, title;
  if (!user_param(req, res, &user) || !title_param(req, res, &title))
    return;
  bool ps4 = false;
  if (save_dir(user, title, &ps4).empty()) {
    fail(res, 409, "no_save", "This user has no save of the game yet. Start the game once as this user and save, then upload.");
    return;
  }
  if (static_cast<uint64_t>(req.content_length) > rs::kMaxTotal + (1u << 20)) {
    fail(res, 413, "payload_too_large", "A save zip is at most 8 GiB.");
    return;
  }
  const std::string stamp = rs::make_stamp(time(nullptr), "-upload");
  const std::string folder = std::string(kRoot) + "/" + stamp + "/" + user;
  if (!make_folders(folder)) {
    fail(res, 500, "io", "The backup folder could not be made.");
    return;
  }
  bool replaced = false;
  if (!receive_large_file(req, res, folder, title + ".zip", zip_head, &replaced, "This is not a zip file.")) {
    (void)rmdir(folder.c_str());
    (void)rmdir(folder.substr(0, folder.rfind('/')).c_str());
    return;
  }
  const std::string path = folder + "/" + title + ".zip";
  rs::Plan plan;
  std::string manifest, error;
  Json m = json(nullptr);
  if (saves::check_zip(path, title, ps4, &plan, &manifest, &error)) {
    m = json(onion_cjson::parse_exact(manifest.data(), manifest.size()));
    const char *mt = onion_cjson::string_item(m.get(), "title_id", title.c_str());
    if (title != mt)
      error = std::string("This zip is a save of ") + mt + ", not " + title + ".";
  }
  if (!error.empty()) {
    remove_backup(path);
    fail(res, 422, "bad_zip", error.c_str());
    return;
  }
  const std::string refusal = rs::restore_refusal(onion_cjson::string_item(m.get(), "user", ""),
                                                  onion_cjson::string_item(m.get(), "console", ""),
                                                  user, console_tag(), false);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "id", (stamp + "/" + user + "/" + title).c_str());
  cJSON_AddStringToObject(data, "title_id", title.c_str());
  cJSON_AddStringToObject(data, "user", user.c_str());
  cJSON_AddNumberToObject(data, "files", static_cast<double>(plan.files.size()));
  cJSON_AddNumberToObject(data, "bytes", static_cast<double>(plan.total));
  /* "" = made here for this user; else why a restore would refuse or need force */
  cJSON_AddStringToObject(data, "check", refusal.c_str());
  changed("saves");
  ok(res, data, 201);
}

} // namespace

void register_saves() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/saves", Authed, list_saves);
  route(Method::Get, "/api/v1/saves/backups", Authed, list_backups);
  route(Method::Get, "/api/v1/saves/job", Authed, get_job);
  /* a backup only reads the saves and writes under /data/AniketosHEN/saves */
  route(Method::Post, "/api/v1/saves/backup", Authed | Mutating, start_backup);
  route(Method::Get, "/api/v1/saves/backups/{stamp}/{user}/{title}/zip", Authed, download);
  route(Method::Delete, "/api/v1/saves/backups/{stamp}/{user}/{title}", kDanger, delete_backup);
  route(Method::Post, "/api/v1/saves/backups/{stamp}/{user}/{title}/restore", kDanger, restore);
  route(Method::Post, "/api/v1/saves/{user}/{title}/upload", kDanger | Streamed | Large, upload);
}

} // namespace web::api
