/* /api/v1/files: the web file manager. Browses /data, the USB / extended
   drives mounted now and a read-only "System" root; writes only inside /data
   and those drives, never over an existing name except the text editor's
   save (connect/files_rules.hpp).
   Copy, move, delete, create zip and unpack run as one background job
   (SSE `files`). Paths come
   from the web, so every one goes through realpath and the rules first. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/files_rules.hpp"
#include "connect/files_tree.hpp"
#include "connect/files_zip.hpp"
#include "connect/look_rules.hpp"
#include "connect/package_rules.hpp"
#include <onion/log.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <set>
#include <utility>
#include <string>
#include <strings.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

namespace rules = web::files_rules;
namespace tree = web::files_tree;
using rules::Err;
using Roots = std::vector<rules::Root>;

constexpr size_t kMaxList = 5000;
constexpr size_t kMaxResults = 2000;
constexpr size_t kMaxVisited = 200000;
constexpr int kSearchSeconds = 8;
constexpr size_t kMaxText = 1024 * 1024;
constexpr size_t kDefaultText = 64 * 1024;
constexpr size_t kMaxJobPaths = 1000;
constexpr size_t kMaxFailed = 50;
constexpr uint64_t kMaxMeasured = 1000000; /* entries counted for a job's total */
constexpr size_t kChunk = 1024 * 1024;
constexpr uint64_t kBudgetSlack = 1000; /* entries a copy may find beyond the measured ones */

bool answer(Response &res, Err e) {
  if (e == Err::None)
    return true;
  if (e == Err::Io) /* the only error the reply cannot explain: keep the system's reason */
    LOG_WARN("[files] failed: errno %d (%s)", rules::last_io_errno(), strerror(rules::last_io_errno()));
  fail(res, rules::status(e), rules::code(e), rules::message(e));
  return false;
}

std::string query(const Request &req, const char *name) {
  const auto it = req.query.find(name);
  return it == req.query.end() ? std::string() : it->second;
}

std::string join(const std::string &dir, const std::string &name) {
  return dir == "/" ? "/" + name : dir + "/" + name;
}

std::string base_name(const std::string &path) {
  return path.substr(path.find_last_of('/') + 1);
}

/* /data, every USB / extended drive mounted under /mnt right now (only real
   mount points), and "/" read-only. */
Roots roots() {
  Roots out;
  char real[PATH_MAX];
  if (realpath("/data", real))
    out.push_back({"data", "/data", real, "Internal storage", "internal", true});
  std::vector<std::string> drives;
  if (DIR *dir = opendir("/mnt")) {
    while (const dirent *entry = readdir(dir)) {
      const std::string path = std::string("/mnt/") + entry->d_name;
      struct statfs st {};
      if (rules::drive_mount(path) && statfs(path.c_str(), &st) == 0 &&
          path == st.f_mntonname)
        drives.push_back(path);
    }
    closedir(dir);
  }
  std::sort(drives.begin(), drives.end());
  for (const std::string &path : drives) {
    const std::string id = path.substr(5);
    const bool usb = id.compare(0, 3, "usb") == 0;
    /* shortcut: extended storage is read-only until a console shows what
       ext0/ext1 hold (installed games are system-managed); then allow the
       user's own drives by mount source or fstype. */
    out.push_back({id, path, realpath(path.c_str(), real) ? real : path,
                   (usb ? "USB drive " : "Extended storage ") + id.substr(3),
                   usb ? "usb" : "ext", usb});
  }
  out.push_back({"system", "/", "/", "System", "system", false});
  return out;
}

/* Reading @real: never /dev or /proc; outside the writable roots (the
   System root, or a foreign mount inside /data) only for a trusted session:
   that is the console's own data. */
bool may_read(const Request &req, Response &res, const std::string &real, const Roots &all) {
  if (!answer(res, rules::may_read(real)))
    return false;
  struct statfs fs {}; /* devfs / procfs mounted anywhere else */
  if (statfs(real.c_str(), &fs) == 0 && rules::special_fs(fs.f_fstypename))
    return answer(res, Err::Forbidden);
  return rules::may_write_in(real, all) == Err::None ||
         rules::may_change(real, all) == Err::None || require_trusted(req, res);
}

/* ?path= resolved and readable. */
bool read_param(const Request &req, Response &res, const char *name, const Roots &all,
                std::string *real) {
  return answer(res, rules::resolve(query(req, name), real)) && may_read(req, res, *real, all);
}

const char *type_of(mode_t mode) {
  return S_ISDIR(mode) ? "dir" : S_ISREG(mode) ? "file" : S_ISLNK(mode) ? "link" : "other";
}

bool is_part(const std::string &name) {
  const size_t n = std::strlen(rules::kPart);
  return name.size() > n && name.compare(name.size() - n, n, rules::kPart) == 0;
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

/* Free bytes internal storage keeps (saves and the system share it). */
uint64_t margin_for(const std::string &real, const Roots &all) {
  const rules::Root *root = rules::writable_root(real, all);
  return root && root->kind == "internal" ? web::package_rules::kFreeSpaceMargin : 0;
}

/* ---- browsing ------------------------------------------------------------- */

void get_roots(Request &, Response &res) {
  cJSON *data = cJSON_CreateArray();
  for (const rules::Root &root : roots()) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", root.id.c_str());
    cJSON_AddStringToObject(o, "path", root.path.c_str());
    cJSON_AddStringToObject(o, "label", root.label.c_str());
    cJSON_AddStringToObject(o, "kind", root.kind.c_str());
    cJSON_AddBoolToObject(o, "writable", root.writable);
    struct statvfs st {};
    const bool known = statvfs(root.real.c_str(), &st) == 0;
    const double unit = known ? static_cast<double>(st.f_frsize) : 0;
    cJSON_AddNumberToObject(o, "total", known ? static_cast<double>(st.f_blocks) * unit : 0);
    cJSON_AddNumberToObject(o, "free", known ? static_cast<double>(st.f_bavail) * unit : 0);
    cJSON_AddItemToArray(data, o);
  }
  ok(res, data);
}

struct Entry {
  std::string name;
  struct stat st {};
};

void list(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  const bool hidden = query(req, "hidden") == "1";
  DIR *dir = opendir(real.c_str());
  if (!dir) {
    answer(res, errno == ENOTDIR ? Err::BadPath : rules::from_errno(errno));
    return;
  }
  std::vector<Entry> entries;
  bool truncated = false;
  while (const dirent *d = readdir(dir)) {
    const std::string name = d->d_name;
    if (name == "." || name == ".." || (!hidden && (name[0] == '.' || is_part(name))))
      continue;
    if (entries.size() >= kMaxList) {
      truncated = true;
      break;
    }
    Entry e{name};
    if (lstat(join(real, name).c_str(), &e.st) == 0)
      entries.push_back(e);
  }
  closedir(dir);
  std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
    const bool ad = S_ISDIR(a.st.st_mode), bd = S_ISDIR(b.st.st_mode);
    if (ad != bd)
      return ad;
    return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
  });
  cJSON *items = cJSON_CreateArray();
  for (const Entry &e : entries) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", e.name.c_str());
    cJSON_AddStringToObject(o, "type", type_of(e.st.st_mode));
    cJSON_AddNumberToObject(o, "size", S_ISREG(e.st.st_mode) ? static_cast<double>(e.st.st_size) : 0);
    cJSON_AddNumberToObject(o, "mtime", static_cast<double>(e.st.st_mtime));
    cJSON_AddNumberToObject(o, "mode", static_cast<double>(e.st.st_mode & 07777));
    cJSON_AddItemToArray(items, o);
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(real, all).c_str());
  cJSON_AddStringToObject(data, "root", rules::root_id(real, all).c_str());
  cJSON_AddBoolToObject(data, "writable", rules::may_write_in(real, all) == Err::None);
  cJSON_AddItemToObject(data, "entries", items);
  cJSON_AddBoolToObject(data, "truncated", truncated);
  ok(res, data);
}

void stat_path(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  struct stat st {};
  if (stat(real.c_str(), &st) != 0) {
    answer(res, rules::from_errno(errno));
    return;
  }
  const bool dir = S_ISDIR(st.st_mode);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(real, all).c_str());
  cJSON_AddStringToObject(data, "type", type_of(st.st_mode));
  cJSON_AddNumberToObject(data, "size", dir ? 0 : static_cast<double>(st.st_size));
  cJSON_AddNumberToObject(data, "mtime", static_cast<double>(st.st_mtime));
  cJSON_AddNumberToObject(data, "mode", static_cast<double>(st.st_mode & 07777));
  /* a folder: may we write into it; anything else: may we change it */
  cJSON_AddBoolToObject(data, "writable",
                        (dir ? rules::may_write_in(real, all) : rules::may_change(real, all)) ==
                            Err::None);
  if (dir)
    if (DIR *d = opendir(real.c_str())) {
      size_t items = 0;
      const bool hidden = query(req, "hidden") == "1";
      while (const dirent *e = readdir(d)) /* what a listing shows */
        if (std::strcmp(e->d_name, ".") && std::strcmp(e->d_name, "..") &&
            (hidden || (e->d_name[0] != '.' && !is_part(e->d_name))) && ++items >= kMaxVisited)
          break;
      closedir(d);
      cJSON_AddNumberToObject(data, "items", static_cast<double>(items));
    }
  ok(res, data);
}

/* A Content-Type a browser may show inline without running anything. */
const char *preview_type(const std::string &name) {
  static const struct {
    const char *ext, *type;
  } kTypes[] = {
      {"png", "image/png"},   {"jpg", "image/jpeg"},  {"jpeg", "image/jpeg"},
      {"gif", "image/gif"},   {"webp", "image/webp"}, {"bmp", "image/bmp"},
      {"mp4", "video/mp4"},   {"m4v", "video/mp4"},   {"webm", "video/webm"},
      {"mov", "video/quicktime"}, {"mkv", "video/x-matroska"},
      {"mp3", "audio/mpeg"},  {"wav", "audio/wav"},   {"ogg", "audio/ogg"},
      {"m4a", "audio/mp4"},   {"flac", "audio/flac"}, {"aac", "audio/aac"},
      {"pdf", "application/pdf"},
  };
  static const char *kText[] = {"txt", "log", "ini", "cfg", "conf", "json", "xml", "md",
                                "csv", "yml", "yaml", "lua", "js",  "css",  "html", "htm",
                                "sh",  "py",  "c",   "h",   "cpp", "hpp", "toml"};
  const size_t dot = name.find_last_of('.');
  if (dot == std::string::npos || dot == 0)
    return "application/octet-stream";
  const std::vector<std::string> ext = rules::parse_ext(name.substr(dot + 1));
  if (ext.empty())
    return "application/octet-stream";
  for (const auto &t : kTypes)
    if (ext[0] == t.ext)
      return t.type;
  for (const char *t : kText)
    if (ext[0] == t)
      return "text/plain; charset=utf-8"; /* never rendered as a page */
  return "application/octet-stream";
}

/* Content-Disposition with an ASCII fallback and the UTF-8 name. */
std::string disposition(const std::string &name, bool inline_view) {
  std::string ascii, encoded;
  static const char kHex[] = "0123456789ABCDEF";
  for (const char ch : name) {
    const unsigned char c = static_cast<unsigned char>(ch);
    ascii += c >= 0x20 && c < 0x7f && c != '"' && c != '\\' && c != ';' ? ch : '_';
    if (std::isalnum(c) || c == '.' || c == '-' || c == '_')
      encoded += ch;
    else {
      encoded += '%';
      encoded += kHex[c >> 4];
      encoded += kHex[c & 15];
    }
  }
  return std::string(inline_view ? "inline" : "attachment") + "; filename=\"" + ascii +
         "\"; filename*=UTF-8''" + encoded;
}

void download(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  int fd = -1;
  struct stat st {};
  if (!answer(res, tree::open_file(real, &fd, &st)))
    return;
  const long long size = static_cast<long long>(st.st_size);
  long long first = 0, last = size - 1;
  const auto range = req.headers.find("range");
  switch (web::look_rules::parse_range(range == req.headers.end() ? "" : range->second, size,
                                       &first, &last)) {
  case web::look_rules::Range::Unsatisfiable:
    close(fd);
    fail(res, 416, "range_not_satisfiable", "Ask for one byte range inside the file.");
    res.headers.emplace_back("Content-Range", "bytes */" + std::to_string(size));
    return;
  case web::look_rules::Range::Part:
    res.status = 206;
    res.headers.emplace_back("Content-Range", "bytes " + std::to_string(first) + "-" +
                                                  std::to_string(last) + "/" +
                                                  std::to_string(size));
    break;
  case web::look_rules::Range::Whole:
    break;
  }
  const bool inline_view = query(req, "inline") == "1";
  const std::string name = base_name(real);
  res.content_type = inline_view ? preview_type(name) : "application/octet-stream";
  res.headers.emplace_back("Content-Disposition", disposition(name, inline_view));
  res.headers.emplace_back("Accept-Ranges", "bytes");
  res.file_fd = fd;
  res.file_offset = first;
  res.file_length = size == 0 ? 0 : last - first + 1;
}

void text(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  size_t max = kDefaultText;
  if (const std::string q = query(req, "max"); !q.empty()) {
    char *end = nullptr;
    const unsigned long long n = std::strtoull(q.c_str(), &end, 10);
    if (!end || *end || n < 1 || n > kMaxText) {
      fail(res, 400, "bad_max", "max is 1 to 1048576 bytes.");
      return;
    }
    max = static_cast<size_t>(n);
  }
  int fd = -1;
  struct stat st {};
  if (!answer(res, tree::open_file(real, &fd, &st)))
    return;
  std::string bytes(max, '\0');
  size_t got = 0;
  while (got < max) {
    const ssize_t n = read(fd, bytes.data() + got, max - got);
    if (n <= 0)
      break;
    got += static_cast<size_t>(n);
  }
  close(fd);
  bytes.resize(got);
  const bool truncated = static_cast<uint64_t>(st.st_size) > got;
  const bool utf8 = rules::utf8_text(bytes, truncated);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "text", utf8 ? bytes.c_str() : "");
  cJSON_AddBoolToObject(data, "truncated", truncated);
  cJSON_AddStringToObject(data, "encoding", utf8 ? "utf-8" : "binary");
  /* what the editor loaded: save_text takes them back */
  cJSON_AddNumberToObject(data, "size", static_cast<double>(st.st_size));
  cJSON_AddNumberToObject(data, "mtime", static_cast<double>(st.st_mtime));
  ok(res, data);
}

void search(Request &req, Response &res) {
  const Roots all = roots();
  std::string real;
  if (!read_param(req, res, "path", all, &real))
    return;
  rules::Filter f;
  f.q = query(req, "q");
  for (char &c : f.q)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  const std::string type = query(req, "type");
  f.type = type == "file" ? 1 : type == "dir" ? 2 : 0;
  f.ext = rules::parse_ext(query(req, "ext"));
  const std::pair<const char *, int64_t *> bounds[] = {{"min_size", &f.min_size},
                                                       {"max_size", &f.max_size}};
  for (const auto &[key, bound] : bounds)
    if (const std::string v = query(req, key); !v.empty()) {
      char *end = nullptr;
      const long long n = std::strtoll(v.c_str(), &end, 10);
      if (!end || *end || n < 0) {
        fail(res, 400, "bad_size", "Sizes are whole numbers of bytes.");
        return;
      }
      *bound = n;
    }
  /* other filesystems below the start only for a trusted session */
  struct stat start {};
  const bool any_fs = trusted(req);
  const bool hidden = query(req, "hidden") == "1";
  if (stat(real.c_str(), &start) != 0) {
    answer(res, rules::from_errno(errno));
    return;
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(kSearchSeconds);
  std::vector<std::string> stack{real};
  cJSON *results = cJSON_CreateArray();
  size_t found = 0, visited = 0;
  bool truncated = false;
  while (!stack.empty() && !truncated) {
    const std::string dir = std::move(stack.back());
    stack.pop_back();
    DIR *d = opendir(dir.c_str());
    if (!d)
      continue;
    while (const dirent *e = readdir(d)) {
      if (!std::strcmp(e->d_name, ".") || !std::strcmp(e->d_name, "..") ||
          (!hidden && (e->d_name[0] == '.' || is_part(e->d_name))))
        continue; /* as in a listing; a hidden folder is not entered either */
      if (++visited > kMaxVisited || found >= kMaxResults ||
          ((visited & 255) == 0 && std::chrono::steady_clock::now() > deadline)) {
        truncated = true;
        break;
      }
      const std::string path = join(dir, e->d_name);
      struct stat st {};
      if (rules::may_read(path) != Err::None || lstat(path.c_str(), &st) != 0)
        continue;
      const bool is_dir = S_ISDIR(st.st_mode);
      if (is_dir && (any_fs || st.st_dev == start.st_dev))
        stack.push_back(path); /* links are listed, never followed */
      if (!rules::matches(f, e->d_name, is_dir, S_ISREG(st.st_mode) ? st.st_size : 0))
        continue;
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "path", rules::shown(path, all).c_str());
      cJSON_AddStringToObject(o, "name", e->d_name);
      cJSON_AddStringToObject(o, "type", type_of(st.st_mode));
      cJSON_AddNumberToObject(o, "size", S_ISREG(st.st_mode) ? static_cast<double>(st.st_size) : 0);
      cJSON_AddNumberToObject(o, "mtime", static_cast<double>(st.st_mtime));
      cJSON_AddItemToArray(results, o);
      ++found;
    }
    closedir(d);
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "results", results);
  cJSON_AddNumberToObject(data, "visited", static_cast<double>(visited));
  cJSON_AddBoolToObject(data, "truncated", truncated);
  ok(res, data);
}

/* ---- temp files ("<name>.ak-part") ------------------------------------------- */

/* An upload's temp file (full path), removed unless committed while it is
   still the file made. */
struct Part {
  std::string path;
  struct stat st {};
  int fd = -1;
  bool committed = false;
  ~Part() {
    if (fd >= 0)
      close(fd);
    if (!path.empty() && !committed)
      rules::drop(path, st);
  }
};

/* ---- upload ------------------------------------------------------------------ */

std::atomic<bool> uploading{false}; /* one upload at a time: disk */

void upload(Request &req, Response &res) {
  const Roots all = roots();
  std::string dir;
  if (!answer(res, rules::resolve(query(req, "dir"), &dir)) ||
      !answer(res, rules::may_write_in(dir, all)))
    return;
  const std::string name = query(req, "name");
  const bool rename = query(req, "on_conflict") == "rename";
  if (!rules::new_name(name)) {
    answer(res, Err::BadName);
    return;
  }
  std::string free;
  if (!answer(res, rules::free_name(dir, name, rename, &free)))
    return;
  if (uploading.exchange(true)) {
    fail(res, 409, "busy", "Another upload is running.");
    return;
  }
  struct Slot {
    ~Slot() { uploading = false; }
  } slot;
  const uint64_t size = static_cast<uint64_t>(req.content_length);
  /* the folder as checked now; every later step re-checks it, so a pulled
     drive fails, never writes to the empty mount folder left on the system
     disk */
  const rules::Root *root = rules::writable_root(dir, all);
  struct stat root_st {}, dir_st {};
  if (!root || stat(root->real.c_str(), &root_st) != 0) {
    answer(res, Err::ReadOnly);
    return;
  }
  if (!answer(res, tree::check_dir(dir, root_st.st_dev, &dir_st)) ||
      !answer(res, tree::room(dir, size, margin_for(dir, all))))
    return;
  Part part;
  if (!answer(res, tree::open_part(dir, name, &part.path, &part.fd, &part.st, &dir_st)))
    return;
  std::vector<uint8_t> buf(kChunk);
  for (uint64_t received = 0; received < size;) {
    size_t filled = 0;
    while (filled < buf.size() && received + filled < size) {
      const uint64_t left = size - received - filled;
      const size_t want = left < buf.size() - filled ? static_cast<size_t>(left)
                                                     : buf.size() - filled;
      size_t got = 0;
      if (!read_body(req, buf.data() + filled, want, &got) || got == 0) {
        fail(res, 400, "incomplete", "The upload ended early.");
        return;
      }
      filled += got;
    }
    if (!write_all(part.fd, buf.data(), filled)) {
      const int e = errno;
      LOG_WARN("[files] upload: write failed: errno %d (%s)", e, strerror(e));
      answer(res, rules::from_errno(e));
      return;
    }
    received += filled;
  }
  /* still our file in the folder as checked, on the root's filesystem */
  struct stat part_st {};
  const bool same = fstat(part.fd, &part_st) == 0 && part_st.st_dev == dir_st.st_dev &&
                    part_st.st_ino == part.st.st_ino && rules::same_folder(dir, &dir_st);
  const int synced = fsync(part.fd) == 0 ? 0 : errno;
  if (synced)
    LOG_WARN("[files] upload: fsync failed: errno %d (%s)", synced, strerror(synced));
  close(part.fd);
  part.fd = -1;
  std::string made;
  if (synced || !same) {
    answer(res, synced ? rules::from_errno(synced) : Err::ReadOnly);
    return;
  }
  if (!answer(res, rules::may_write_in(dir, roots())) ||
      !answer(res, rules::commit_file(part.path, dir, name, rename, &made, &dir_st)))
    return;
  part.committed = true;
  changed("files");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(made, all).c_str());
  ok(res, data, 201);
}

/* ---- text editor: the one write over an existing file --------------------------- */

/* The body (UTF-8, up to kMaxText) replaces regular file ?path, written to a
   temp file first, only while the file is still the one the editor loaded
   (?size, ?mtime from GET /files/text). */
void save_text(Request &req, Response &res) {
  const Roots all = roots();
  std::string real, dir, name;
  if (!answer(res, rules::resolve_entry(query(req, "path"), &real)) ||
      !answer(res, rules::may_change(real, all)) ||
      !answer(res, rules::split_parent(real, &dir, &name) ? Err::None : Err::BadPath))
    return;
  const uint64_t size = static_cast<uint64_t>(req.content_length);
  if (size > kMaxText) {
    fail(res, 413, "too_large", "The editor saves up to 1 MiB.");
    return;
  }
  int fd = -1;
  struct stat old {};
  if (!answer(res, tree::open_file(real, &fd, &old)))
    return;
  close(fd);
  if (query(req, "size") != std::to_string(old.st_size) ||
      query(req, "mtime") != std::to_string(old.st_mtime)) {
    fail(res, 409, "changed", "The file changed on the console; open it again.");
    return;
  }
  std::string bytes(static_cast<size_t>(size), '\0');
  for (size_t filled = 0; filled < bytes.size();) {
    size_t got = 0;
    if (!read_body(req, bytes.data() + filled, bytes.size() - filled, &got) || got == 0) {
      fail(res, 400, "incomplete", "The upload ended early.");
      return;
    }
    filled += got;
  }
  if (!rules::utf8_text(bytes, false)) {
    fail(res, 400, "not_text", "The editor saves UTF-8 text only.");
    return;
  }
  const rules::Root *root = rules::writable_root(dir, all);
  struct stat root_st {}, dir_st {};
  if (!root || stat(root->real.c_str(), &root_st) != 0) {
    answer(res, Err::ReadOnly);
    return;
  }
  if (!answer(res, tree::check_dir(dir, root_st.st_dev, &dir_st)) ||
      !answer(res, tree::room(dir, size, margin_for(dir, all))))
    return;
  Part part;
  if (!answer(res, tree::open_part(dir, name, &part.path, &part.fd, &part.st, &dir_st)))
    return;
  (void)fchmod(part.fd, old.st_mode & 0777); /* exFAT has no modes */
  const bool written = write_all(part.fd, reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()) &&
                       fsync(part.fd) == 0;
  const int e = errno;
  close(part.fd);
  part.fd = -1;
  if (!written) {
    LOG_WARN("[files] save text: write failed: errno %d (%s)", e, strerror(e));
    answer(res, rules::from_errno(e));
    return;
  }
  const Err replaced = rules::replace_file(part.path, dir, name, old, &dir_st);
  if (replaced == Err::Exists) {
    fail(res, 409, "changed", "The file changed on the console; open it again.");
    return;
  }
  if (!answer(res, replaced))
    return;
  part.committed = true;
  changed("files");
  struct stat now {};
  (void)lstat(real.c_str(), &now);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(real, all).c_str());
  cJSON_AddNumberToObject(data, "size", static_cast<double>(now.st_size));
  cJSON_AddNumberToObject(data, "mtime", static_cast<double>(now.st_mtime));
  ok(res, data);
}

/* ---- mkdir, rename ------------------------------------------------------------- */

void make_folder(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const Roots all = roots();
  std::string parent, name, dir, made;
  if (!rules::split_parent(onion_cjson::string_item(body.get(), "path", ""), &parent, &name)) {
    answer(res, Err::BadPath);
    return;
  }
  if (!answer(res, rules::resolve(parent, &dir)) ||
      !answer(res, rules::may_write_in(dir, all)) ||
      !answer(res, rules::new_name(name) ? Err::None : Err::BadName))
    return;
  const bool rename = std::string(onion_cjson::string_item(body.get(), "on_conflict", "")) == "rename";
  if (!answer(res, rules::make_dir(dir, name, rename, &made)))
    return;
  changed("files");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(made, all).c_str());
  ok(res, data, 201);
}

void rename_entry(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const Roots all = roots();
  std::string real, dir, old_name, made;
  const std::string name = onion_cjson::string_item(body.get(), "name", "");
  if (!answer(res, rules::resolve_entry(onion_cjson::string_item(body.get(), "path", ""), &real)) ||
      !answer(res, rules::may_change(real, all)) ||
      !answer(res, rules::new_name(name) ? Err::None : Err::BadName) ||
      !answer(res, rules::split_parent(real, &dir, &old_name) ? Err::None : Err::BadPath))
    return;
  if (name == old_name) {
    made = real;
  } else {
    /* shortcut: a case-only rename on a case-insensitive drive (exFAT) answers
       exists; rename through a third name until someone needs it. */
    const bool rename = std::string(onion_cjson::string_item(body.get(), "on_conflict", "")) == "rename";
    if (!answer(res, rules::move_entry(real, dir, name, rename, &made)))
      return;
    changed("files");
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "path", rules::shown(made, all).c_str());
  ok(res, data);
}

/* ---- the one job: copy, move or delete, SSE `files` ------------------------------ */

struct JobState {
  std::mutex mu; /* guards everything but cancel */
  bool running = false;
  unsigned id = 0;
  std::string kind, state = "idle", name, error;
  uint64_t done = 0, total = 0; /* bytes (copy, move) or entries (delete) */
  size_t items_done = 0, items_total = 0, skipped = 0;
  std::vector<std::string> made, failed; /* shown paths */
  time_t sent = 0;
  std::atomic<bool> cancel{false};
  /* the request */
  std::vector<std::string> paths;
  std::string dest;
  dev_t dest_dev = 0; /* dest as checked: a pulled drive or swapped folder differs */
  ino_t dest_ino = 0;
  bool rename = false;
  std::string target; /* zip, unzip: the name of the zip / folder made */
  Roots roots;
};
JobState job;

cJSON *job_json() { /* job.mu held */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "job", job.id);
  cJSON_AddStringToObject(o, "kind", job.kind.c_str());
  cJSON_AddStringToObject(o, "state", job.state.c_str());
  cJSON_AddBoolToObject(o, "finished", !job.running);
  cJSON_AddNumberToObject(o, "done", static_cast<double>(job.done));
  cJSON_AddNumberToObject(o, "total", static_cast<double>(job.total));
  cJSON_AddStringToObject(o, "unit", job.kind == "delete" ? "items" : "bytes");
  cJSON_AddNumberToObject(o, "items_done", static_cast<double>(job.items_done));
  cJSON_AddNumberToObject(o, "items_total", static_cast<double>(job.items_total));
  cJSON_AddNumberToObject(o, "skipped", static_cast<double>(job.skipped));
  cJSON_AddStringToObject(o, "name", job.name.c_str());
  if (!job.error.empty())
    cJSON_AddStringToObject(o, "error", job.error.c_str());
  cJSON *made = cJSON_AddArrayToObject(o, "made");
  for (const std::string &m : job.made)
    cJSON_AddItemToArray(made, cJSON_CreateString(m.c_str()));
  cJSON *failed = cJSON_AddArrayToObject(o, "failed");
  for (const std::string &f : job.failed)
    cJSON_AddItemToArray(failed, cJSON_CreateString(f.c_str()));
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
  sse_broadcast("files", text);
}

void add_done(uint64_t n) {
  {
    std::lock_guard<std::mutex> g(job.mu);
    job.done += n;
  }
  send_job(false);
}

/* The job's target folder as checked now against the request's (dev, inode):
   a pulled drive or a swapped folder fails. */
Err dest_now(const Roots &now, struct stat *dest_st) {
  std::string real;
  if (rules::resolve(job.dest, &real) != Err::None || real != job.dest)
    return Err::ReadOnly;
  Err e = rules::may_write_in(job.dest, now);
  if (e == Err::None)
    e = tree::check_dir(job.dest, job.dest_dev, dest_st);
  return e != Err::None ? e : dest_st->st_ino == job.dest_ino ? Err::None : Err::ReadOnly;
}

/* One item of the job. Minutes may have passed since the request (a big
   measure, earlier items): the paths are checked again against the drives
   mounted now and the target against its (dev, inode) from the request;
   the walks re-check each folder before every step. */
Err run_item(const std::string &kind, const std::string &src, uint64_t size, tree::Walk &w,
             std::string *made, bool *partial) {
  const Roots now = roots();
  const bool copy = kind == "copy";
  std::string dir, name, real;
  if (!rules::split_parent(src, &dir, &name))
    return Err::BadPath;
  Err e = copy ? rules::resolve(src, &real) : rules::resolve_entry(src, &real);
  if (e != Err::None)
    return e;
  if (real != src)
    return Err::NotFound; /* a folder on the way was renamed or swapped */
  e = copy ? rules::may_read(real) : rules::may_change(real, now);
  if (e != Err::None)
    return e;
  struct stat parent_st {}, st {};
  if (lstat(dir.c_str(), &parent_st) != 0 || lstat(src.c_str(), &st) != 0)
    return rules::from_errno(errno);
  w.dev = st.st_dev;
  if (kind == "delete") {
    w.count_removed = true;
    return tree::remove_tree(w, dir, parent_st, name);
  }
  struct stat dest_st {};
  if ((e = dest_now(now, &dest_st)) != Err::None)
    return e;
  if (!copy && st.st_dev == job.dest_dev) {
    if (!rules::same_folder(dir, &parent_st))
      return Err::NotFound;
    e = rules::move_entry(src, job.dest, name, job.rename, made, &dest_st);
    if (e == Err::None && w.progress)
      w.progress(size);
    return e;
  }
  const size_t skipped = w.skipped;
  e = tree::copy_tree(w, src, job.dest, dest_st, name, job.rename, made);
  if (e != Err::None && !made->empty()) { /* the half copy: a folder this job made */
    tree::Walk undo;
    undo.dev = job.dest_dev;
    (void)tree::remove_tree(undo, job.dest, dest_st, base_name(*made));
    made->clear();
  }
  if (e != Err::None || copy)
    return e;
  if (w.skipped != skipped) { /* links or devices were not copied: keep the source */
    *partial = true;
    return Err::None;
  }
  return tree::remove_tree(w, dir, parent_st, name); /* the copy is whole: drop the source */
}

/* Create zip (every path into one zip) or unpack (one zip into a new folder),
   the paths checked again as run_item does. *why: a code beyond Err's. */
Err run_archive(const std::string &kind, const std::vector<std::string> &paths, tree::Walk &w,
                std::string *made, std::string *why) {
  const Roots now = roots();
  for (const std::string &p : paths) {
    std::string real;
    if (rules::resolve(p, &real) != Err::None || real != p)
      return Err::NotFound;
    if (const Err e = rules::may_read(real); e != Err::None)
      return e;
  }
  struct stat dest_st {};
  if (const Err e = dest_now(now, &dest_st); e != Err::None)
    return e;
  return kind == "zip"
             ? files_zip::zip_tree(w, paths, job.dest, dest_st, job.target, job.rename, made, why)
             : files_zip::unzip_tree(w, paths[0], job.dest, dest_st, job.target, job.rename, made,
                                     why);
}

void *job_thread(void *) {
  std::vector<std::string> paths;
  std::string kind;
  Roots all;
  {
    std::lock_guard<std::mutex> g(job.mu);
    paths = job.paths;
    kind = job.kind;
    all = job.roots;
  }
  std::vector<uint64_t> sizes;
  uint64_t total = 0, entries_all = 0, need = 0;
  for (const std::string &p : paths) {
    struct stat st {};
    uint64_t bytes = 0, entries = 0;
    if (lstat(p.c_str(), &st) == 0)
      tree::measure(p, st.st_dev, &bytes, &entries, kMaxMeasured, &job.cancel,
                    kind == "zip");
    if (kind == "unzip") { /* what comes out of it */
      files_zip::Plan plan;
      (void)files_zip::plan_file(p, &plan);
      bytes = plan.bytes;
    }
    sizes.push_back(bytes);
    total += kind == "delete" ? entries : bytes;
    entries_all += entries;
    if (kind == "copy" || kind == "zip" || kind == "unzip" ||
        (kind == "move" && st.st_dev != job.dest_dev))
      need += bytes; /* a zip: at most its files' bytes (stored), plus headers */
  }
  {
    std::lock_guard<std::mutex> g(job.mu);
    job.total = total;
  }
  send_job(true);
  tree::Walk w;
  w.cancel = &job.cancel;
  w.progress = add_done;
  w.current = [](const std::string &name) {
    std::lock_guard<std::mutex> g(job.mu);
    job.name = name;
  };
  w.margin = kind == "delete" ? 0 : margin_for(job.dest, all);
  if (entries_all < kMaxMeasured)
    w.entries_left = entries_all + kBudgetSlack;
  std::string error;
  if (kind != "delete") { /* the whole copy must fit before anything starts */
    struct stat dest_st {};
    Err e = tree::check_dir(job.dest, job.dest_dev, &dest_st);
    if (e == Err::None)
      e = tree::room(job.dest, need, w.margin);
    if (e != Err::None)
      error = rules::code(e);
  }
  const bool refused = !error.empty();
  const bool archive = kind == "zip" || kind == "unzip"; /* one step for all paths */
  for (size_t i = 0; i < (archive ? 1 : paths.size()) && !refused && !job.cancel; ++i) {
    std::string made, why;
    bool partial = false;
    const Err e = archive ? run_archive(kind, paths, w, &made, &why)
                          : run_item(kind, paths[i], sizes[i], w, &made, &partial);
    if (e != Err::None && !job.cancel)
      LOG_WARN("[files] %s %s: %s (errno %d)", kind.c_str(), paths[i].c_str(), rules::code(e),
               rules::last_io_errno());
    std::lock_guard<std::mutex> g(job.mu);
    job.items_done += archive ? paths.size() : 1;
    job.skipped = w.skipped;
    if (!made.empty() && e == Err::None)
      job.made.push_back(rules::shown(made, all));
    if ((e != Err::None || partial) && !job.cancel) {
      if (error.empty())
        error = partial ? "partial" : !why.empty() ? why : rules::code(e);
      if (job.failed.size() < kMaxFailed)
        job.failed.push_back(rules::shown(paths[i], all));
    }
    if (e == Err::NoSpace || e == Err::ReadOnly)
      break; /* the target is full or gone: the rest fails the same way */
  }
  w.buf.clear();
  w.buf.shrink_to_fit();
  {
    std::lock_guard<std::mutex> g(job.mu);
    job.running = false;
    job.state = job.cancel ? "cancelled" : error.empty() ? "ok" : "error";
    job.error = error;
    job.name.clear();
  }
  send_job(true);
  changed("files");
  return nullptr;
}

/* "dest": a folder the web may write into. */
bool target_dir(const cJSON *body, Response &res, const Roots &all, std::string *dest,
                struct stat *dest_st) {
  if (!answer(res, rules::resolve(onion_cjson::string_item(body, "dest", ""), dest)) ||
      !answer(res, rules::may_write_in(*dest, all)))
    return false;
  if (stat(dest->c_str(), dest_st) != 0)
    return answer(res, rules::from_errno(errno));
  if (!S_ISDIR(dest_st->st_mode)) {
    fail(res, 400, "bad_path", "The target is not a folder.");
    return false;
  }
  return true;
}

/* Starts the checked job, 409 while another runs. */
void launch(Response &res, const char *kind, std::vector<std::string> paths,
            const std::string &dest, const struct stat &dest_st, bool rename, const Roots &all,
            const std::string &target = std::string()) {
  cJSON *data = nullptr;
  {
    std::lock_guard<std::mutex> g(job.mu);
    if (job.running) {
      fail(res, 409, "busy", "Another file job is running; wait or cancel it.");
      return;
    }
    job.running = true;
    ++job.id;
    job.kind = kind;
    job.state = "running";
    job.name.clear();
    job.error.clear();
    job.done = job.total = 0;
    job.items_done = job.skipped = 0;
    job.items_total = paths.size();
    job.made.clear();
    job.failed.clear();
    job.sent = 0;
    job.cancel = false;
    job.paths = std::move(paths);
    job.dest = dest;
    job.dest_dev = dest_st.st_dev;
    job.dest_ino = dest_st.st_ino;
    job.rename = rename;
    job.target = target;
    job.roots = all;
    data = job_json();
  }
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 1024 * 1024); /* deep folders recurse */
  pthread_t thread;
  const int err = pthread_create(&thread, &attr, job_thread, nullptr);
  pthread_attr_destroy(&attr);
  if (err != 0) {
    cJSON_Delete(data);
    {
      std::lock_guard<std::mutex> g(job.mu);
      job.running = false;
      job.state = "error";
      job.error = "thread";
    }
    fail(res, 500, "thread", "No worker thread could be started.");
    return;
  }
  pthread_detach(thread);
  send_job(true);
  ok(res, data, 202);
}

/* POST /copy, /move, /delete: checks every path now (answers 4xx before
   anything starts), then runs the job. Rename, move and delete act on a
   link itself, never on what it points to. */
void start_job(Request &req, Response &res, const char *kind) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const Roots all = roots();
  const bool del = std::strcmp(kind, "delete") == 0;
  const bool copy = std::strcmp(kind, "copy") == 0;
  const bool rename =
      std::string(onion_cjson::string_item(body.get(), "on_conflict", "")) == "rename";
  const cJSON *list = onion_cjson::item(body.get(), "paths");
  const int count = cJSON_IsArray(list) ? cJSON_GetArraySize(list) : 0;
  if (count < 1 || static_cast<size_t>(count) > kMaxJobPaths) {
    fail(res, 400, "bad_path", "Send \"paths\": 1 to 1000 paths.");
    return;
  }
  std::string dest;
  struct stat dest_st {};
  if (!del && !target_dir(body.get(), res, all, &dest, &dest_st))
    return;
  std::vector<std::string> paths;
  std::set<std::string> seen, names;
  for (const cJSON *item = list->child; item; item = item->next) {
    std::string real;
    if (!cJSON_IsString(item) ||
        !answer(res, copy ? rules::resolve(item->valuestring, &real)
                          : rules::resolve_entry(item->valuestring, &real)))
      return;
    if (copy ? !may_read(req, res, real, all) : !answer(res, rules::may_change(real, all)))
      return;
    if (!seen.insert(real).second)
      continue;
    std::string parent, leaf;
    if (!del && !copy && rules::split_parent(real, &parent, &leaf) && parent == dest)
      continue; /* already there: never renamed to "x (2)" */
    if (!del) {
      const std::string name = base_name(real);
      if (real == "/" || rules::inside(dest, real) || tree::holds(real, dest)) {
        fail(res, 400, "bad_path", "A folder cannot go into itself.");
        return;
      }
      struct stat st {};
      if (!rename && (lstat(join(dest, name).c_str(), &st) == 0 || !names.insert(name).second)) {
        answer(res, Err::Exists);
        return;
      }
    }
    paths.push_back(real);
  }
  if (paths.empty()) {
    fail(res, 400, "bad_path", "It is already in that folder.");
    return;
  }
  launch(res, kind, std::move(paths), dest, dest_st, rename, all);
}

/* POST /zip {paths, dest, name, on_conflict}: one zip @name in dest of
   everything in paths (each under its own name, links followed like a copy). */
void start_zip(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const Roots all = roots();
  const std::string name = onion_cjson::string_item(body.get(), "name", "");
  const bool rename =
      std::string(onion_cjson::string_item(body.get(), "on_conflict", "")) == "rename";
  const cJSON *list = onion_cjson::item(body.get(), "paths");
  const int count = cJSON_IsArray(list) ? cJSON_GetArraySize(list) : 0;
  std::string dest;
  struct stat dest_st {};
  if (count < 1 || static_cast<size_t>(count) > kMaxJobPaths) {
    fail(res, 400, "bad_path", "Send \"paths\": 1 to 1000 paths.");
    return;
  }
  if (!answer(res, rules::new_name(name) ? Err::None : Err::BadName) ||
      !target_dir(body.get(), res, all, &dest, &dest_st))
    return;
  std::vector<std::string> paths;
  std::set<std::string> seen, names;
  for (const cJSON *item = list->child; item; item = item->next) {
    std::string real;
    if (!cJSON_IsString(item) || !answer(res, rules::resolve(item->valuestring, &real)) ||
        !may_read(req, res, real, all))
      return;
    if (real == "/") {
      fail(res, 400, "bad_path", "The whole console cannot go into a zip.");
      return;
    }
    if (!seen.insert(real).second)
      continue;
    if (!names.insert(base_name(real)).second) { /* search results from two folders */
      fail(res, 400, "bad_path", "Two of the items have the same name; a zip holds one.");
      return;
    }
    paths.push_back(real);
  }
  struct stat st {};
  if (!rename && lstat(join(dest, name).c_str(), &st) == 0) {
    answer(res, Err::Exists);
    return;
  }
  launch(res, "zip", std::move(paths), dest, dest_st, rename, all, name);
}

/* POST /unzip {path, dest, on_conflict}: zip path into a new folder in dest
   named after it ("x.zip" -> "x"); the archive is checked before the job. */
void start_unzip(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const Roots all = roots();
  const bool rename =
      std::string(onion_cjson::string_item(body.get(), "on_conflict", "")) == "rename";
  std::string real, dest;
  struct stat dest_st {};
  if (!answer(res, rules::resolve(onion_cjson::string_item(body.get(), "path", ""), &real)) ||
      !may_read(req, res, real, all) || !target_dir(body.get(), res, all, &dest, &dest_st))
    return;
  files_zip::Plan plan;
  const Err e = files_zip::plan_file(real, &plan);
  if (e == Err::BadPath && !plan.error.empty()) {
    fail(res, 400, "bad_zip", plan.error.c_str());
    return;
  }
  if (!answer(res, e))
    return;
  std::string name = base_name(real);
  if (const size_t dot = name.find_last_of('.'); dot != std::string::npos && dot > 0)
    name.resize(dot);
  struct stat st {};
  if (!rename && lstat(join(dest, name).c_str(), &st) == 0) {
    answer(res, Err::Exists);
    return;
  }
  launch(res, "unzip", {real}, dest, dest_st, rename, all, name);
}

void get_job(Request &req, Response &res) {
  uint32_t current = 0, id = 0;
  {
    std::lock_guard<std::mutex> g(job.mu);
    current = job.id;
  }
  if (!task_param(req, res, current, &id))
    return;
  std::lock_guard<std::mutex> g(job.mu);
  ok(res, job_json());
}

void cancel_job(Request &req, Response &res) {
  uint32_t current = 0, id = 0;
  {
    std::lock_guard<std::mutex> g(job.mu);
    current = job.id;
  }
  if (!task_param(req, res, current, &id))
    return;
  std::lock_guard<std::mutex> g(job.mu);
  if (!job.running) {
    fail(res, 409, "not_running", "The job is not running.");
    return;
  }
  job.cancel = true;
  ok(res, job_json(), 202);
}

} // namespace

void register_files() {
  /* every write needs a PIN or a TV approval: a file dropped into a
     homebrew autostart folder runs code at the next boot */
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/files/roots", Authed, get_roots);
  route(Method::Get, "/api/v1/files/list", Authed, list);
  route(Method::Get, "/api/v1/files/stat", Authed, stat_path);
  route(Method::Get, "/api/v1/files/download", Authed, download);
  route(Method::Get, "/api/v1/files/text", Authed, text);
  route(Method::Get, "/api/v1/files/search", Authed, search);
  route(Method::Post, "/api/v1/files/upload", kDanger | Streamed | Large | Empty, upload);
  route(Method::Post, "/api/v1/files/text", kDanger | Streamed | Empty, save_text);
  route(Method::Post, "/api/v1/files/mkdir", kDanger, make_folder);
  route(Method::Post, "/api/v1/files/rename", kDanger, rename_entry);
  route(Method::Post, "/api/v1/files/copy", kDanger,
        [](Request &req, Response &res) { start_job(req, res, "copy"); });
  route(Method::Post, "/api/v1/files/move", kDanger,
        [](Request &req, Response &res) { start_job(req, res, "move"); });
  route(Method::Post, "/api/v1/files/delete", kDanger,
        [](Request &req, Response &res) { start_job(req, res, "delete"); });
  route(Method::Post, "/api/v1/files/zip", kDanger, start_zip);
  route(Method::Post, "/api/v1/files/unzip", kDanger, start_unzip);
  route(Method::Get, "/api/v1/files/jobs/{id}", Authed, get_job);
  route(Method::Delete, "/api/v1/files/jobs/{id}", Authed | Mutating, cancel_job);
}

} // namespace web::api
