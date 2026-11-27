/* /api/v1/themes: Themes in Connect (ZhiThemes by Zhi - modified for
   AniketosHEN; themes contract section 5). The .ztheme files under
   /data/AniketosHEN/themes are read and written here through the shared
   store (source/themes); ShellUI applies them (bridge ops themes.*). Writes
   are Authed|Mutating, confined to the themes folder. Assets:
   themes_assets.cpp; SteamGridDB / motionbgs: themes_web.cpp; packs:
   themes_pack.cpp. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "connect/look_rules.hpp"
#include "connect/payload_rules.hpp"
#include "themes_internal.hpp"

#include <onion/report.h>

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

namespace web::api {

namespace th = web::themes;
using AkThemes::Field;
using AkThemes::Type;

std::string theme_path(const std::string &name) { return std::string(th::kRoot) + "/" + name + ".ztheme"; }

std::string request_header(const Request &req, const char *name) {
  const auto it = req.headers.find(name);
  return it == req.headers.end() ? std::string() : it->second;
}

bool replace_wanted(const Request &req) {
  const std::string v = request_header(req, "x-replace");
  return v == "1" || v == "true";
}

bool theme_param(Request &req, Response &res, std::string *name) {
  if (!text_param(req, res, "name", name, 64))
    return false;
  if (!AkThemes::ValidThemeName(*name)) {
    fail(res, 400, "invalid_name", "Theme names use letters, digits, '.', '-' and '_' (at most 40).");
    return false;
  }
  struct stat st {};
  if (stat(theme_path(*name).c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    fail(res, 404, "not_found", "There is no theme of this name.");
    return false;
  }
  return true;
}

/* util's own part of .tmp (the store's util writes go here too); ShellUI
   has .tmp/shellui and cleans only that one. */
std::string temp_dir() {
  const std::string dir = std::string(th::kRoot) + "/.tmp/util";
  return make_folders(dir) ? dir : std::string();
}

void serve_fd(Request &req, Response &res, int fd, const char *type, const char *cache) {
  namespace rules = web::look_rules;
  struct stat st {};
  if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    if (fd >= 0)
      close(fd);
    fail(res, 404, "not_found", "There is no such file.");
    return;
  }
  const long long size = static_cast<long long>(st.st_size);
  long long first = 0, last = size - 1;
  switch (rules::parse_range(request_header(req, "range"), size, &first, &last)) {
  case rules::Range::Unsatisfiable:
    close(fd);
    fail(res, 416, "range_not_satisfiable", "Ask for one byte range inside the file.");
    res.headers.emplace_back("Content-Range", "bytes */" + std::to_string(size));
    return;
  case rules::Range::Part:
    res.status = 206;
    res.headers.emplace_back("Content-Range", "bytes " + std::to_string(first) + "-" +
                                                  std::to_string(last) + "/" + std::to_string(size));
    break;
  case rules::Range::Whole:
    if (size == 0) {
      close(fd);
      res.content_type = type;
      return;
    }
    break;
  }
  res.content_type = type;
  res.headers.emplace_back("Accept-Ranges", "bytes");
  if (cache)
    res.headers.emplace_back("Cache-Control", cache);
  res.file_fd = fd;
  res.file_offset = first;
  res.file_length = last - first + 1;
}

namespace {

constexpr const char *kRoot = th::kRoot;
constexpr int kStateMs = 1500;
constexpr int kOpMs = 8000; /* first enable builds the Aniketos theme */

/* ---- JSON shapes ------------------------------------------------------------------ */

cJSON *typed(const Field &f, std::string_view raw) {
  if (f.type == Type::Bool)
    return cJSON_CreateBool(raw == "true");
  if (f.type == Type::Num)
    return cJSON_CreateNumber(std::strtod(std::string(raw).c_str(), nullptr));
  std::string text;
  th::unquote(raw, &text);
  return cJSON_CreateString(text.c_str());
}

const char *type_name(Type t) {
  switch (t) {
  case Type::Bool: return "bool";
  case Type::Num: return "num";
  case Type::Color: return "color";
  case Type::Choice: return "choice";
  case Type::Text: return "text";
  case Type::File: return "file";
  }
  return "text";
}

const char *asset_name(AkThemes::Asset a) {
  for (const th::Kind &k : th::kKinds)
    if (k.asset == a)
      return k.name;
  return nullptr;
}

/* ShellUI's themes.state, or null when ShellUI does not answer now. */
cJSON *bridge_state() {
  std::string reply;
  if (!bridge_call("themes.state", "{}", reply, kStateMs))
    return nullptr;
  return onion_cjson::parse_exact(reply.data(), reply.size());
}

/* Best effort: ShellUI reloads the theme; false when it does not answer. */
bool bridge_reload() {
  std::string reply;
  return bridge_call("themes.reload", "{}", reply, kOpMs);
}

cJSON *report_json(const AkThemes::ParseReport &r) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "taken", r.taken);
  cJSON_AddNumberToObject(o, "unsafe", r.unsafe);
  cJSON_AddNumberToObject(o, "clamped", r.clamped);
  cJSON_AddNumberToObject(o, "unknown", r.unknown);
  cJSON_AddNumberToObject(o, "bad_tokens", r.bad_tokens);
  return o;
}

/* GET /themes/{name}: every catalog field with its value (stock when the
   file has none), the kept unknown keys, the TOKENS block, the parse report. */
cJSON *theme_json(const AkThemes::Theme &theme, const AkThemes::ParseReport &report) {
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", theme.name.c_str());
  cJSON_AddBoolToObject(data, "active", AkThemes::Store::ActiveName(kRoot) == theme.name);
  /* Themes r2 (D34): the file's mtime, matched against the measured boxes */
  struct stat st {};
  cJSON_AddNumberToObject(data, "modified",
                          stat(theme_path(theme.name).c_str(), &st) == 0 ? static_cast<double>(st.st_mtime) : 0);
  cJSON *values = cJSON_AddObjectToObject(data, "values");
  cJSON *set = cJSON_AddArrayToObject(data, "set");
  for (const Field &f : AkThemes::Fields()) {
    const std::string *raw = theme.Raw(f.key);
    cJSON_AddItemToObject(values, f.key, typed(f, raw ? *raw : std::string_view(f.stock)));
    if (raw)
      cJSON_AddItemToArray(set, cJSON_CreateString(f.key));
  }
  cJSON *kept = cJSON_AddArrayToObject(data, "kept");
  for (const AkThemes::Entry &e : theme.values)
    if (!AkThemes::FindField(e.key))
      cJSON_AddItemToArray(kept, cJSON_CreateString(e.key.c_str()));
  cJSON *tokens = cJSON_AddObjectToObject(data, "tokens");
  for (const AkThemes::Entry &e : theme.tokens)
    cJSON_AddStringToObject(tokens, e.key.c_str(), e.raw.c_str());
  cJSON_AddItemToObject(data, "report", report_json(report));
  return data;
}

bool read_theme(Response &res, const std::string &name, AkThemes::Theme *theme,
                AkThemes::ParseReport *report) {
  std::string error;
  if (!AkThemes::Store::Read(kRoot, name, theme, report, &error)) {
    fail(res, 422, "unreadable", error.empty() ? "The theme file could not be read." : error.c_str());
    return false;
  }
  return true;
}

void answer_theme(Response &res, const std::string &name, int status = 200) {
  AkThemes::Theme theme;
  AkThemes::ParseReport report;
  if (read_theme(res, name, &theme, &report))
    ok(res, theme_json(theme, report), status);
}

/* ---- list, catalog, switches ---------------------------------------------------------- */

void list_themes(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON *state = bridge_state();
  const cJSON *enabled = onion_cjson::item(state, "enabled");
  if (cJSON_IsBool(enabled))
    cJSON_AddBoolToObject(data, "enabled", cJSON_IsTrue(enabled));
  else
    cJSON_AddNullToObject(data, "enabled");
  const std::string active = AkThemes::Store::ActiveName(kRoot);
  cJSON_AddStringToObject(data, "active", active.c_str());
  cJSON_AddStringToObject(data, "credit", AkThemes::kCredit);
  cJSON_AddStringToObject(data, "url", AkThemes::kZhiUrl);
  if (state)
    cJSON_AddItemToObject(data, "status", state);
  else
    cJSON_AddNullToObject(data, "status");
  cJSON *list = cJSON_AddArrayToObject(data, "themes");
  for (const AkThemes::Store::Summary &s : AkThemes::Store::List(kRoot)) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "name", s.name.c_str());
    cJSON_AddBoolToObject(item, "active", s.name == active);
    cJSON_AddNumberToObject(item, "bytes", static_cast<double>(s.bytes));
    cJSON_AddNumberToObject(item, "modified", static_cast<double>(s.modified));
    cJSON_AddNumberToObject(item, "wallpapers", s.wallpapers);
    cJSON_AddNumberToObject(item, "icons", s.icons);
    cJSON_AddNumberToObject(item, "fonts", s.fonts);
    cJSON_AddBoolToObject(item, "readable", s.readable);
    cJSON_AddItemToArray(list, item);
  }
  ok(res, data);
}

void list_fields(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON *groups = cJSON_AddArrayToObject(data, "groups");
  cJSON *fields = cJSON_AddArrayToObject(data, "fields");
  std::vector<std::string> seen;
  for (const Field &f : AkThemes::Fields()) {
    bool known = false;
    for (const std::string &g : seen)
      known |= g == f.group;
    if (!known) {
      seen.emplace_back(f.group);
      bool ours = true, supported = false;
      for (const Field &o : AkThemes::Fields())
        if (std::strcmp(o.group, f.group) == 0) {
          ours = ours && (o.flags & AkThemes::kOurs);
          supported = supported || (o.flags & AkThemes::kSupported);
        }
      cJSON *g = cJSON_CreateObject();
      cJSON_AddStringToObject(g, "id", f.group);
      cJSON_AddBoolToObject(g, "ours", ours);
      cJSON_AddBoolToObject(g, "supported", supported);
      cJSON_AddItemToArray(groups, g);
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "key", f.key);
    cJSON_AddStringToObject(o, "type", type_name(f.type));
    cJSON_AddItemToObject(o, "stock", typed(f, f.stock));
    cJSON_AddStringToObject(o, "group", f.group);
    if (f.type == Type::Num) {
      cJSON_AddNumberToObject(o, "min", f.min);
      cJSON_AddNumberToObject(o, "max", f.max);
    }
    if (f.type == Type::Choice) {
      cJSON *choices = cJSON_AddArrayToObject(o, "choices");
      const std::string all = f.choices ? f.choices : "";
      for (size_t at = 0; at <= all.size();) {
        size_t bar = all.find('|', at);
        if (bar == std::string::npos)
          bar = all.size();
        /* "|left|right": the empty first choice only when the list starts with '|' */
        if (!(at == 0 && bar == 0 && all.empty()))
          cJSON_AddItemToArray(choices, cJSON_CreateString(all.substr(at, bar - at).c_str()));
        at = bar + 1;
      }
    }
    if (const char *asset = f.type == Type::File ? asset_name(f.asset) : nullptr)
      cJSON_AddStringToObject(o, "asset", asset);
    cJSON_AddBoolToObject(o, "supported", f.flags & AkThemes::kSupported);
    cJSON_AddBoolToObject(o, "ours", f.flags & AkThemes::kOurs);
    cJSON_AddBoolToObject(o, "personal", f.flags & AkThemes::kPersonal);
    cJSON_AddBoolToObject(o, "native", f.flags & AkThemes::kNative);
    cJSON_AddBoolToObject(o, "js", f.flags & AkThemes::kJs);
    cJSON_AddItemToArray(fields, o);
  }
  res.headers.emplace_back("Cache-Control", "private, max-age=300");
  ok(res, data);
}

void set_enabled(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *on = onion_cjson::item(body.get(), "on");
  if (!cJSON_IsBool(on)) {
    fail(res, 400, "invalid_value", "Send {\"on\": true} or {\"on\": false}.");
    return;
  }
  cJSON *args = cJSON_CreateObject();
  cJSON_AddBoolToObject(args, "on", cJSON_IsTrue(on));
  cJSON *reply = nullptr;
  if (!bridge_json(res, "themes.set_enabled", args, kOpMs, &reply))
    return;
  changed("themes");
  ok(res, reply);
}

/* themes.import_zhithemes / themes.rebuild: ShellUI's own work. */
void bridge_op(Response &res, const char *op) {
  cJSON *reply = nullptr;
  if (!bridge_json(res, op, nullptr, kOpMs, &reply))
    return;
  changed("themes");
  ok(res, reply);
}

/* ---- one theme ------------------------------------------------------------------- */

bool new_name(Response &res, const std::string &name) {
  if (!th::usable_theme_name(name)) {
    fail(res, 400, "invalid_name",
         th::reserved_name(name) ? "This name is taken by the site; pick another."
                                 : "Theme names use letters, digits, '.', '-' and '_' (at most 40), "
                                   "not starting with '.' or '-'.");
    return false;
  }
  struct stat st {};
  if (lstat(theme_path(name).c_str(), &st) == 0) {
    fail(res, 409, "exists", "A theme of this name exists.");
    return false;
  }
  return true;
}

void create_theme(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string name = onion_cjson::string_item(body.get(), "name", "");
  const std::string from = onion_cjson::string_item(body.get(), "from", "");
  if (!new_name(res, name))
    return;
  if (!from.empty()) {
    struct stat st {};
    if (!AkThemes::ValidThemeName(from) || stat(theme_path(from).c_str(), &st) != 0) {
      fail(res, 404, "not_found", "The theme to copy is not there.");
      return;
    }
  }
  std::string error;
  if (!AkThemes::Store::Create(kRoot, name, from, &error)) {
    fail(res, 500, "io", error.empty() ? "The theme could not be made." : error.c_str());
    return;
  }
  changed("themes");
  answer_theme(res, name, 201);
}

void get_theme(Request &req, Response &res) {
  std::string name;
  if (theme_param(req, res, &name))
    answer_theme(res, name);
}

/* {"values": {key: value | null}}: each through Theme::Set (typed), null =
   back to stock; nothing is written when one value is refused. */
void put_theme(Request &req, Response &res) {
  std::string name;
  if (!theme_param(req, res, &name))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *values = onion_cjson::item(body.get(), "values");
  if (!cJSON_IsObject(values)) {
    fail(res, 400, "invalid_json", "Send {\"values\": {\"key\": value}}.");
    return;
  }
  AkThemes::Theme theme;
  AkThemes::ParseReport report;
  if (!read_theme(res, name, &theme, &report))
    return;
  const cJSON *v = nullptr;
  cJSON_ArrayForEach(v, values) {
    const Field *f = v->string ? AkThemes::FindField(v->string) : nullptr;
    if (!f) {
      res.status = 400;
      cJSON *err = cJSON_CreateObject();
      cJSON *e = cJSON_AddObjectToObject(err, "error");
      cJSON_AddStringToObject(e, "code", "unknown_field");
      cJSON_AddStringToObject(e, "message", "This field is not one of the theme's fields.");
      cJSON_AddStringToObject(e, "field", v->string ? v->string : "");
      res.body = onion_cjson::print_owned(err);
      return;
    }
    if (cJSON_IsNull(v)) {
      theme.Reset(f->key);
      continue;
    }
    std::string raw, error;
    /* Themes r2 (D32, F8): a number out of the field's range is refused, not clamped */
    if (f->type == Type::Num && cJSON_IsNumber(v) && !th::in_range(*f, v->valuedouble)) {
      res.status = 400;
      cJSON *err = cJSON_CreateObject();
      cJSON *e = cJSON_AddObjectToObject(err, "error");
      cJSON_AddStringToObject(e, "code", "invalid_value");
      cJSON_AddStringToObject(e, "message", "This number is outside the field's range.");
      cJSON_AddStringToObject(e, "field", f->key);
      cJSON_AddNumberToObject(e, "min", f->min);
      cJSON_AddNumberToObject(e, "max", f->max);
      res.body = onion_cjson::print_owned(err);
      return;
    }
    if (f->type == Type::Bool && cJSON_IsBool(v))
      raw = cJSON_IsTrue(v) ? "true" : "false";
    else if (f->type == Type::Num && cJSON_IsNumber(v))
      raw = th::num_raw(v->valuedouble);
    else if (f->type != Type::Bool && f->type != Type::Num && cJSON_IsString(v))
      raw = AkThemes::Quote(v->valuestring);
    if (raw.empty() || !theme.Set(f->key, raw, &error)) {
      res.status = 400;
      cJSON *err = cJSON_CreateObject();
      cJSON *e = cJSON_AddObjectToObject(err, "error");
      cJSON_AddStringToObject(e, "code", "invalid_value");
      cJSON_AddStringToObject(e, "message", error.empty() ? "This value does not fit the field." : error.c_str());
      cJSON_AddStringToObject(e, "field", f->key);
      res.body = onion_cjson::print_owned(err);
      return;
    }
  }
  std::string error;
  if (!AkThemes::Store::Write(kRoot, theme, &error)) {
    fail(res, 500, "io", error.empty() ? "The theme could not be saved." : error.c_str());
    return;
  }
  const bool active = AkThemes::Store::ActiveName(kRoot) == name;
  const bool reloaded = active && bridge_reload();
  changed("themes");
  cJSON *data = theme_json(theme, report);
  cJSON_AddBoolToObject(data, "reloaded", reloaded);
  ok(res, data);
}

void use_theme(Request &req, Response &res) {
  std::string name;
  if (!theme_param(req, res, &name))
    return;
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "name", name.c_str());
  cJSON *reply = nullptr;
  if (!bridge_json(res, "themes.use", args, kOpMs, &reply))
    return;
  changed("themes");
  ok(res, reply);
}

void rename_theme(Request &req, Response &res) {
  std::string name;
  if (!theme_param(req, res, &name))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string to = onion_cjson::string_item(body.get(), "to", "");
  if (to == name) {
    answer_theme(res, name);
    return;
  }
  if (!new_name(res, to))
    return;
  const bool active = AkThemes::Store::ActiveName(kRoot) == name;
  std::string error;
  if (!AkThemes::Store::Rename(kRoot, name, to, &error)) {
    fail(res, 500, "io", error.empty() ? "The theme could not be renamed." : error.c_str());
    return;
  }
  if (active)
    bridge_reload();
  changed("themes");
  answer_theme(res, to);
}

void delete_theme(Request &req, Response &res) {
  std::string name;
  if (!theme_param(req, res, &name))
    return;
  if (AkThemes::Store::ActiveName(kRoot) == name) {
    fail(res, 409, "active_theme", "This theme is in use; pick another one first.");
    return;
  }
  std::string error;
  if (!AkThemes::Store::Remove(kRoot, name, &error)) {
    fail(res, 500, "io", error.empty() ? "The theme could not be deleted." : error.c_str());
    return;
  }
  changed("themes");
  ok(res, nullptr);
}

void attach(Response &res, const std::string &file) {
  res.headers.emplace_back("Content-Disposition", "attachment; filename=\"" + file + "\"");
  res.headers.emplace_back("Cache-Control", "no-store");
}

void get_file(Request &req, Response &res) {
  std::string name;
  if (!theme_param(req, res, &name))
    return;
  AkThemes::Theme theme;
  AkThemes::ParseReport report;
  if (!read_theme(res, name, &theme, &report))
    return;
  res.body = AkThemes::Serialize(theme, false);
  res.content_type = "text/plain; charset=utf-8";
  attach(res, name + ".ztheme");
}

std::atomic<unsigned> serial{0};

/* A fresh name in .tmp: no two requests ever share one. */
std::string temp_name(const std::string &dir, const char *what) {
  return dir + "/" + what + "-" + std::to_string(static_cast<long long>(time(nullptr))) + "-" +
         std::to_string(getpid()) + "-" + std::to_string(++serial);
}

void get_pack(Request &req, Response &res) {
  std::string name;
  if (!theme_param(req, res, &name))
    return;
  AkThemes::Theme theme;
  AkThemes::ParseReport report;
  if (!read_theme(res, name, &theme, &report))
    return;
  const std::string tmp = temp_dir();
  if (tmp.empty()) {
    fail(res, 500, "io", "The console could not make a temporary folder.");
    return;
  }
  const std::string zip = temp_name(tmp, "pack") + ".zip";
  th::Packed packed;
  if (!th::write_pack(theme, kRoot, th::kDataRoot, zip, &packed)) {
    if (packed.error == "no_space")
      fail(res, 507, "no_space", "Not enough free space on the console for the pack.");
    else
      fail(res, 500, "io", packed.error.c_str());
    return;
  }
  const int fd = open(zip.c_str(), O_RDONLY);
  unlink(zip.c_str()); /* gone from the folder; the open fd keeps it until sent */
  attach(res, name + ".zip");
  res.headers.emplace_back("X-Pack-Files", std::to_string(packed.files));
  res.headers.emplace_back("X-Pack-Missing", std::to_string(packed.missing));
  serve_fd(req, res, fd, "application/zip", nullptr);
}

/* ---- import (5.2) --------------------------------------------------------------------- */

std::atomic<bool> importing{false};

uint64_t free_bytes(const std::string &path) {
  struct statvfs vfs {};
  if (statvfs(path.c_str(), &vfs) != 0)
    return 0;
  return static_cast<uint64_t>(vfs.f_bavail) * static_cast<uint64_t>(vfs.f_frsize);
}

bool write_all(int fd, const void *data, size_t size) {
  const char *p = static_cast<const char *>(data);
  while (size) {
    const ssize_t k = write(fd, p, size);
    if (k <= 0) {
      if (k < 0 && errno == EINTR)
        continue;
      return false;
    }
    p += k;
    size -= static_cast<size_t>(k);
  }
  return true;
}

/* The upload into @path; false after answering. */
bool receive(Request &req, Response &res, const std::string &path, uint8_t head[4]) {
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
  if (fd < 0) {
    fail(res, 500, "io", "No temporary file could be made.");
    return false;
  }
  std::vector<uint8_t> buf(1024 * 1024);
  uint64_t got_all = 0;
  const uint64_t size = static_cast<uint64_t>(req.content_length);
  bool good = true;
  while (good && got_all < size) {
    const uint64_t left = size - got_all;
    size_t got = 0;
    if (!read_body(req, buf.data(), left < buf.size() ? static_cast<size_t>(left) : buf.size(), &got) ||
        got == 0) {
      fail(res, 400, "incomplete", "The upload ended early.");
      good = false;
      break;
    }
    for (size_t i = 0; i < got && got_all + i < 4; ++i)
      head[got_all + i] = buf[i];
    if (!write_all(fd, buf.data(), got)) {
      if (errno == ENOSPC)
        fail(res, 507, "no_space", "The console ran out of space.");
      else
        fail(res, 500, "io", "The upload could not be written.");
      good = false;
      break;
    }
    got_all += got;
  }
  close(fd);
  return good;
}

std::string read_small(const std::string &path, size_t max) {
  std::string text;
  const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
  if (fd < 0)
    return text;
  char buf[65536];
  ssize_t k;
  while ((k = read(fd, buf, sizeof(buf))) > 0 && text.size() <= max)
    text.append(buf, static_cast<size_t>(k));
  close(fd);
  return text;
}

std::string raw_value(const std::string &text, const std::string &key) {
  const auto ident = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
  };
  for (size_t at = text.find(key); at != std::string::npos;
       at = text.find(key, at + key.size())) {
    if (at > 0 && ident(text[at - 1]))
      continue;
    size_t p = at + key.size();
    while (p < text.size() && (text[p] == ' ' || text[p] == '\t'))
      ++p;
    if (p >= text.size() || text[p] != ':')
      continue;
    ++p;
    while (p < text.size() && (text[p] == ' ' || text[p] == '\t'))
      ++p;
    if (p < text.size() && text[p] == '\'') {
      const size_t close = text.find('\'', p + 1);
      if (close != std::string::npos)
        return text.substr(p, close - p + 1);
      continue;
    }
    size_t e = p;
    while (e < text.size() && text[e] != ',' && text[e] != '\n' && text[e] != '}')
      ++e;
    while (e > p && (text[e - 1] == ' ' || text[e - 1] == '\t' || text[e - 1] == '\r'))
      --e;
    if (e > p)
      return text.substr(p, e - p);
  }
  return {};
}

/* POST /themes/import?name=: a .ztheme text or a pack (.zip, "PK\3\4"). */
void import_theme(Request &req, Response &res) {
  const uint64_t size = static_cast<uint64_t>(req.content_length);
  if (size < 8 || size > th::kMaxPackSize) {
    fail(res, 413, "too_large", "A theme or pack is 8 bytes to 4 GiB.");
    return;
  }
  const std::string tmp = temp_dir();
  if (tmp.empty()) {
    fail(res, 500, "io", "The console could not make a temporary folder.");
    return;
  }
  if (free_bytes(tmp) < size * 2 + 256 * th::kMiB) {
    fail(res, 507, "no_space", "Not enough free space on the console (twice the pack and 256 MiB).");
    return;
  }
  if (importing.exchange(true)) {
    fail(res, 409, "busy", "Another theme is being imported.");
    return;
  }
  struct Slot { /* the staging folder goes on every way out */
    std::string dir;
    ~Slot() {
      if (!dir.empty())
        th::remove_tree(dir);
      importing = false;
    }
  } slot;
  slot.dir = temp_name(tmp, "import");
  if (mkdir(slot.dir.c_str(), 0777) != 0) {
    fail(res, 500, "io", "The console could not make a temporary folder.");
    return;
  }
  const std::string upload = slot.dir + "/upload.bin";
  uint8_t head[4] = {};
  if (!receive(req, res, upload, head))
    return;

  th::Unpacked pack;
  const bool zip = head[0] == 'P' && head[1] == 'K' && head[2] == 3 && head[3] == 4;
  if (zip) {
    if (!th::unpack(upload, slot.dir + "/assets", &pack)) {
      if (pack.error == "no_space")
        fail(res, 507, "no_space", "Not enough free space on the console for this pack.");
      else
        fail(res, 400, "bad_pack", pack.error.c_str());
      return;
    }
  } else {
    if (size > AkThemes::kMaxThemeFile) {
      fail(res, 413, "too_large", "A theme file is at most 2 MiB.");
      return;
    }
    pack.theme_text = read_small(upload, AkThemes::kMaxThemeFile);
  }
  unlink(upload.c_str());

  AkThemes::Theme theme;
  AkThemes::ParseReport report;
  std::string error;
  if (!AkThemes::Parse(pack.theme_text, &theme, &report, &error)) {
    fail(res, 400, "not_a_theme", error.empty() ? "This is not a ZhiThemes theme (no var THEME block)." : error.c_str());
    return;
  }
  /* the pack's own file names changed to safe ones: its values follow */
  int renamed = 0;
  for (const th::Unpacked::Asset &a : pack.assets) {
    if (a.file == a.original)
      continue;
    for (const Field &f : AkThemes::Fields())
      if (f.type == Type::File && f.asset == a.kind->asset && theme.Str(f.key) == a.original) {
        std::string ignored;
        if (theme.Set(f.key, AkThemes::Quote(a.file), &ignored))
          ++renamed;
      }
  }
  std::string file_stem = payload_rules::decoded_file_name(request_header(req, "x-filename"));
  file_stem = file_stem.substr(0, file_stem.find_last_of('.'));
  const auto q = req.query.find("name");
  const std::string name = th::import_name(q == req.query.end() ? "" : q->second, pack.info_name,
                                           theme.Str("themeName"), file_stem);
  struct stat st {};
  const bool there = lstat(theme_path(name).c_str(), &st) == 0;
  if (there && !replace_wanted(req)) {
    cJSON *err = cJSON_CreateObject();
    cJSON *e = cJSON_AddObjectToObject(err, "error");
    cJSON_AddStringToObject(e, "code", "exists");
    cJSON_AddStringToObject(e, "message", "A theme of this name exists; send X-Replace: 1 to replace it.");
    cJSON_AddStringToObject(e, "name", name.c_str());
    res.status = 409;
    res.body = onion_cjson::print_owned(err);
    return;
  }
  /* personal values never come from a pack; a replaced theme keeps its own */
  AkThemes::Theme old;
  AkThemes::ParseReport old_report;
  std::string ignored;
  const bool had_old = there && AkThemes::Store::Read(kRoot, name, &old, &old_report, &ignored);
  const std::string salvage = there && !had_old ? read_small(theme_path(name), AkThemes::kMaxThemeFile) : std::string();
  for (const Field &f : AkThemes::Fields()) {
    if (!(f.flags & AkThemes::kPersonal))
      continue;
    theme.Reset(f.key);
    const std::string *raw = had_old ? old.Raw(f.key) : nullptr;
    if (raw) {
      theme.Set(f.key, *raw, &ignored);
    } else if (!salvage.empty()) {
      const std::string found = raw_value(salvage, f.key);
      if (!found.empty())
        theme.Set(f.key, found, &ignored);
    }
  }
  theme.name = name;
  if (!AkThemes::Store::Write(kRoot, theme, &error)) {
    fail(res, 500, "io", error.empty() ? "The theme could not be saved." : error.c_str());
    return;
  }
  int files = 0, failed = 0;
  for (const th::Unpacked::Asset &a : pack.assets) {
    const std::string dir = AkThemes::Store::AssetDir(kRoot, name, a.kind->asset);
    const std::string from = slot.dir + "/assets/" + a.kind->name + "/" + a.file;
    if (dir.empty() || !AkThemes::ValidAssetName(a.file) || !make_folders(dir)) {
      ++failed;
      continue;
    }
    const std::string target = dir + "/" + a.file;
    std::string keep;
    if (access(target.c_str(), F_OK) == 0) {
      keep = std::string(kRoot) + "/.backup/" + name + "/" + a.kind->name;
      if (!make_folders(keep) || rename(target.c_str(), (keep + "/" + a.file).c_str()) != 0) {
        ++failed;
        continue;
      }
    }
    if (rename(from.c_str(), target.c_str()) == 0) {
      ++files;
    } else {
      if (!keep.empty())
        (void)rename((keep + "/" + a.file).c_str(), target.c_str());
      ++failed;
    }
  }
  const bool reloaded = there && AkThemes::Store::ActiveName(kRoot) == name && bridge_reload();
  changed("themes");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", name.c_str());
  cJSON_AddBoolToObject(data, "replaced", there);
  cJSON_AddBoolToObject(data, "pack", zip);
  cJSON_AddBoolToObject(data, "reloaded", reloaded);
  cJSON *r = report_json(report);
  cJSON_AddNumberToObject(r, "files", files);
  cJSON_AddNumberToObject(r, "failed", failed);
  cJSON_AddNumberToObject(r, "skipped", pack.skipped);
  cJSON_AddNumberToObject(r, "renamed", renamed);
  cJSON_AddItemToObject(data, "report", r);
  ok(res, data, 201);
}

/* ---- log ------------------------------------------------------------------------------ */

/* The credit line, then the last 300 [THEMES] lines of ShellUI's log,
   scrubbed like the logs API. */
void get_log(Request &, Response &res) {
  constexpr off_t kTail = 2 * 1024 * 1024;
  std::string raw;
  const int fd = open(ONION_DIST_SHELLUI_LOG_PATH, O_RDONLY);
  struct stat st {};
  if (fd >= 0 && fstat(fd, &st) == 0) {
    const off_t from = st.st_size > kTail ? st.st_size - kTail : 0;
    raw.resize(static_cast<size_t>(st.st_size - from));
    const ssize_t got = pread(fd, raw.data(), raw.size(), from);
    raw.resize(got > 0 ? static_cast<size_t>(got) : 0);
  }
  if (fd >= 0)
    close(fd);
  std::vector<std::string_view> lines;
  for (size_t at = 0; at < raw.size();) {
    size_t nl = raw.find('\n', at);
    if (nl == std::string::npos)
      nl = raw.size();
    const std::string_view line(raw.data() + at, nl - at);
    if (line.find("[THEMES]") != std::string_view::npos)
      lines.push_back(line);
    at = nl + 1;
  }
  std::string picked;
  for (size_t i = lines.size() > 300 ? lines.size() - 300 : 0; i < lines.size(); ++i) {
    picked.append(lines[i]);
    picked += '\n';
  }
  std::string text(picked.size() * 2 + 256, '\0');
  text.resize(onion_report_sanitize(picked.data(), picked.size(), text.data(), text.size(), nullptr));
  res.body = std::string(AkThemes::kCredit) + " (" + AkThemes::kZhiUrl + ")\n" + text;
  res.content_type = "text/plain; charset=utf-8";
  res.headers.emplace_back("Cache-Control", "no-store");
}

} // namespace

void register_themes() {
  constexpr unsigned kWrite = Authed | Mutating;
  /* what a crash or power loss left in util's temp folder (nothing runs yet) */
  th::remove_tree(std::string(kRoot) + "/.tmp/util");
  route(Method::Get, "/api/v1/themes", Authed, list_themes);
  route(Method::Post, "/api/v1/themes", kWrite, create_theme);
  route(Method::Get, "/api/v1/themes/fields", Authed, list_fields);
  route(Method::Post, "/api/v1/themes/enabled", kWrite, set_enabled);
  route(Method::Post, "/api/v1/themes/import", kWrite | Streamed | Large, import_theme);
  route(Method::Post, "/api/v1/themes/import-zhithemes", kWrite,
        [](Request &, Response &res) { bridge_op(res, "themes.import_zhithemes"); });
  route(Method::Post, "/api/v1/themes/rebuild-aniketos", kWrite,
        [](Request &, Response &res) { bridge_op(res, "themes.rebuild"); });
  route(Method::Get, "/api/v1/themes/log", Authed, get_log);
  route(Method::Get, "/api/v1/themes/{name}", Authed, get_theme);
  route(Method::Put, "/api/v1/themes/{name}", kWrite, put_theme);
  route(Method::Delete, "/api/v1/themes/{name}", kWrite, delete_theme);
  route(Method::Post, "/api/v1/themes/{name}/use", kWrite, use_theme);
  route(Method::Post, "/api/v1/themes/{name}/rename", kWrite, rename_theme);
  route(Method::Get, "/api/v1/themes/{name}/file", Authed, get_file);
  route(Method::Get, "/api/v1/themes/{name}/pack", Authed, get_pack);
  register_themes_assets();
  register_themes_web();
}

} // namespace web::api
