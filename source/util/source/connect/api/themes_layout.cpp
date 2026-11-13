/* Themes r2: /api/v1/themes/layout (the personal Home layout, layout.json,
   with ETag / If-Match), /themes/layout/tabs (our custom tabs through the
   bridge ops home_tabs.*), /themes/games (installed titles for the editor's
   lists) and /themes/preview (the Home's measured boxes through the bridge
   op themes.layout). Themes contract r2, section 5. ZhiThemes by Zhi -
   modified for AniketosHEN: the routes are ours, they serve the editor that
   ports his. */
#include "api_common.hpp"
#include "connect/bridge.hpp"
#include "remote_apps.hpp"
#include "themes_internal.hpp"
#include "connect/look_rules.hpp"
#include "themes_preview_rules.hpp"
#include "themes_r2_rules.hpp"

#include <algorithm>
#include <ctime>
#include <map>
#include <chrono>
#include <mutex>
#include <string>
#include <vector>
#include <zstd.h>

namespace web::api {
namespace {

namespace th = web::themes;
namespace layout = AkThemes::Layout;

constexpr int kStateMs = 1500, kOpMs = 8000;
constexpr size_t kMaxTabsBody = 16 * 1024;

/* {"error":{code,message,...extra fields}} */
void fail_with(Response &res, int status, const char *code, const char *message, cJSON *extra) {
  cJSON *root = cJSON_CreateObject();
  cJSON *err = cJSON_AddObjectToObject(root, "error");
  cJSON_AddStringToObject(err, "code", code);
  cJSON_AddStringToObject(err, "message", message);
  cJSON *field = extra ? extra->child : nullptr;
  while (field) {
    cJSON *next = field->next;
    cJSON_AddItemToObject(err, field->string, cJSON_DetachItemViaPointer(extra, field));
    field = next;
  }
  cJSON_Delete(extra);
  res.status = status;
  res.content_type = "application/json";
  res.body = onion_cjson::print_owned(root);
}

/* The layout as the API shows it: the file's JSON plus notes. */
cJSON *layout_json(const layout::Data &d, const layout::Report &report) {
  const std::string text = layout::Serialize(d);
  cJSON *o = onion_cjson::parse_exact(text.data(), text.size());
  if (!o)
    o = cJSON_CreateObject();
  cJSON *notes = cJSON_AddArrayToObject(o, "notes");
  for (const std::string &n : report.notes)
    cJSON_AddItemToArray(notes, cJSON_CreateString(n.c_str()));
  return o;
}

/* Reads the layout; false after answering 409 layout_format. A file that
   cannot be read otherwise counts as empty with a note (the next PUT with
   its ETag replaces it). */
bool current(Response &res, layout::Data *d, layout::Report *report) {
  std::string error;
  if (layout::Read(th::kRoot, d, report, &error))
    return true;
  if (error.compare(0, 7, "format:") == 0) {
    fail(res, 409, "layout_format", "layout.json is in a newer format; this version leaves it alone.");
    return false;
  }
  *d = layout::Data();
  report->notes.push_back("layout.json could not be read (" + error + "); it is shown empty");
  return true;
}

void get_layout(Request &, Response &res) {
  layout::Data d;
  layout::Report report;
  if (!current(res, &d, &report))
    return;
  const std::string etag = layout::ETag(th::kRoot);
  if (!etag.empty())
    res.headers.emplace_back("ETag", etag);
  res.headers.emplace_back("Cache-Control", "no-store");
  ok(res, layout_json(d, report));
}

void put_layout(Request &req, Response &res) {
  if (req.content_length <= 0 || static_cast<size_t>(req.content_length) > layout::kMaxFile) {
    fail(res, 413, "too_large", "A layout is at most 256 KiB.");
    return;
  }
  std::string body(static_cast<size_t>(req.content_length), '\0');
  size_t have = 0;
  while (have < body.size()) {
    size_t got = 0;
    if (!read_body(req, &body[have], body.size() - have, &got) || got == 0) {
      fail(res, 400, "incomplete", "The layout arrived incomplete.");
      return;
    }
    have += got;
  }
  layout::Data d;
  layout::Report report;
  std::string error;
  if (!layout::Parse(body, &d, &report, &error)) {
    cJSON *extra = cJSON_CreateObject();
    const bool format = error.compare(0, 7, "format:") == 0;
    cJSON_AddStringToObject(extra, "path", format ? "format" : "");
    cJSON_AddStringToObject(extra, "reason", format ? "only format 1 is known" : error.c_str());
    fail_with(res, 400, "invalid_layout", "The layout is not valid.", extra);
    return;
  }
  if (report.dropped) { /* strict here: what Parse would drop is an error */
    const std::string &note = report.notes.empty() ? std::string(": invalid") : report.notes[0];
    const size_t colon = note.find(": ");
    cJSON *extra = cJSON_CreateObject();
    cJSON_AddStringToObject(extra, "path", note.substr(0, colon).c_str());
    cJSON_AddStringToObject(extra, "reason",
                            colon == std::string::npos ? note.c_str() : note.substr(colon + 2).c_str());
    fail_with(res, 400, "invalid_layout", "The layout is not valid.", extra);
    return;
  }
  const std::string etag = layout::ETag(th::kRoot);
  if (!th::if_match_ok(request_header(req, "if-match"), etag)) {
    layout::Data now;
    layout::Report now_report;
    if (!current(res, &now, &now_report))
      return;
    cJSON *extra = cJSON_CreateObject();
    cJSON_AddStringToObject(extra, "etag", etag.c_str());
    cJSON_AddItemToObject(extra, "layout", layout_json(now, now_report));
    if (!etag.empty())
      res.headers.emplace_back("ETag", etag);
    fail_with(res, 412, "changed", "The layout changed on the console; merge and send it again.", extra);
    return;
  }
  if (!layout::Write(th::kRoot, "util", d, &error)) {
    fail(res, 500, "io", error.empty() ? "The layout could not be saved." : error.c_str());
    return;
  }
  std::string reply;
  const bool reloaded = bridge_call("themes.reload", "{}", reply, kOpMs);
  changed("themes");
  const std::string fresh = layout::ETag(th::kRoot);
  if (!fresh.empty())
    res.headers.emplace_back("ETag", fresh);
  cJSON *data = layout_json(d, report);
  cJSON_AddBoolToObject(data, "reloaded", reloaded);
  ok(res, data);
}

/* home_tabs.* with the contract's statuses for its own refusals. */
void tabs_call(Response &res, const char *op, const std::string &args) {
  std::string reply;
  if (!bridge_call(op, args, reply, kOpMs)) {
    if (reply == "shellui_unavailable")
      fail(res, 503, "no_shellui", "The console's ShellUI does not answer; open the Home and try again.");
    else if (reply == "slot_taken")
      fail(res, 409, "slot_taken", "That tab place is taken.");
    else if (reply == "bad_icon" || reply == "bad_name")
      fail(res, 422, reply.c_str(), reply == "bad_icon" ? "That icon is not available." : "That name cannot be used.");
    else
      bridge_fail(res, reply);
    return;
  }
  cJSON *data = onion_cjson::parse_exact(reply.data(), reply.size());
  if (!data) {
    fail(res, 502, "bad_reply", "The console sent an unreadable reply.");
    return;
  }
  ok(res, data);
}

void get_tabs(Request &, Response &res) { tabs_call(res, "home_tabs.get", "{}"); }

void put_tabs(Request &req, Response &res) {
  if (req.body.size() > kMaxTabsBody) {
    fail(res, 413, "too_large", "The tabs are at most 16 KiB.");
    return;
  }
  Json body = json_body(req, res);
  if (!body)
    return;
  tabs_call(res, "home_tabs.set", onion_cjson::print_owned(body.release()));
  if (res.status == 200)
    changed("themes");
}

/* The Home's row lists from themes.layout (id -> {space, index}). */
std::map<std::string, std::pair<std::string, int>> home_rows() {
  std::map<std::string, std::pair<std::string, int>> rows;
  std::string reply;
  if (!bridge_call("themes.layout", "{}", reply, kStateMs))
    return rows;
  Json root = json(onion_cjson::parse_exact(reply.data(), reply.size()));
  const cJSON *row = onion_cjson::item(root.get(), "row");
  for (const char *space : {"game", "media"}) {
    int index = 0;
    const cJSON *id = nullptr;
    cJSON_ArrayForEach(id, onion_cjson::item(row, space)) {
      if (cJSON_IsString(id) && AkThemes::ValidTitleId(id->valuestring))
        rows.emplace(id->valuestring, std::make_pair(std::string(space), index));
      ++index; /* folders (F:<name>) take a place too */
    }
  }
  return rows;
}

void get_games(Request &, Response &res) {
  const auto rows = home_rows();
  struct Game {
    std::string id, name, space;
    int row;
  };
  std::vector<Game> games;
  for (const auto &[id, meta] : installed_titles()) {
    if (!remote_apps::valid_title_id(id)) /* system apps (NPXS) and odd folders */
      continue;
    const auto it = rows.find(id);
    games.push_back({id, meta.title.empty() ? id : meta.title,
                     it == rows.end() ? "game" : it->second.first,
                     it == rows.end() ? -1 : it->second.second});
  }
  std::sort(games.begin(), games.end(), [](const Game &a, const Game &b) {
    if ((a.row < 0) != (b.row < 0))
      return a.row >= 0;
    return a.row != b.row ? a.row < b.row : a.name < b.name;
  });
  cJSON *list = cJSON_CreateArray();
  for (const Game &g : games) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", g.id.c_str());
    cJSON_AddStringToObject(o, "name", g.name.c_str());
    cJSON_AddStringToObject(o, "space", g.space.c_str());
    cJSON_AddStringToObject(o, "icon", ("/api/v1/apps/" + g.id + "/icon").c_str());
    cJSON_AddNumberToObject(o, "row", g.row);
    cJSON_AddItemToArray(list, o);
  }
  ok(res, list);
}

void get_preview(Request &, Response &res) {
  std::string reply;
  cJSON *data = bridge_call("themes.layout", "{}", reply, kStateMs)
                    ? onion_cjson::parse_exact(reply.data(), reply.size())
                    : nullptr;
  if (!cJSON_IsObject(data)) {
    cJSON_Delete(data);
    data = cJSON_CreateObject();
    cJSON_AddBoolToObject(data, "measured", false);
  }
  cJSON_DeleteItemFromObjectCaseSensitive(data, "active");
  cJSON_AddStringToObject(data, "active", AkThemes::Store::ActiveName(th::kRoot).c_str());
  res.headers.emplace_back("Cache-Control", "no-store");
  ok(res, data);
}

/* Themes r4: is @path one Home reported (themes.layout tiles)? The
   reported list is read again after 3 s or on a miss; *down when ShellUI
   does not answer. Round 5 (finding 7): the lock is never held over the
   bridge call, and a ShellUI that did not answer is answered 503 at once
   for 3 s, so a page's many pictures do not queue behind it. */
bool preview_reported(const std::string &path, bool *down) {
  static std::mutex lock;
  static std::vector<std::string> paths;
  static long long at = -1000000, down_at = -1000000; /* steady ms */
  const auto now_ms = [] {
    return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                      std::chrono::steady_clock::now().time_since_epoch())
                                      .count());
  };
  const auto has = [&path](const std::vector<std::string> &list) {
    return std::find(list.begin(), list.end(), path) != list.end();
  };
  {
    std::lock_guard<std::mutex> hold(lock);
    const long long now = now_ms();
    if (now - at <= 3000 && has(paths))
      return true;
    if (now - down_at < 3000) {
      *down = true;
      return false;
    }
  }
  std::string reply;
  const bool answered = bridge_call("themes.layout", "{}", reply, kStateMs);
  std::vector<std::string> fresh;
  if (answered) {
    Json root = json(onion_cjson::parse_exact(reply.data(), reply.size()));
    fresh = th::preview::reported_paths(root.get());
  }
  std::lock_guard<std::mutex> hold(lock);
  if (!answered) {
    down_at = now_ms();
    *down = true;
    return false;
  }
  const bool found = has(fresh);
  paths = std::move(fresh);
  at = now_ms();
  return found;
}

/* GET /themes/preview/file?path=: one picture Home reported (r4-row API 2) */
void get_preview_file(Request &req, Response &res) {
  namespace pv = th::preview;
  const auto q = req.query.find("path");
  const std::string path = q == req.query.end() ? std::string() : q->second;
  if (!pv::valid_path(path)) {
    fail(res, 400, "invalid_path", "Give the absolute path of a picture Home shows.");
    return;
  }
  bool down = false;
  if (!preview_reported(path, &down)) {
    if (down)
      fail(res, 503, "shellui_unavailable", "ShellUI does not answer.");
    else
      fail(res, 404, "not_reported", "Home does not show this picture now.");
    return;
  }
  /* ShellUI names the HEN's files as /user/data/..., util reads /data/... */
  const std::string file = path.rfind("/user/data/", 0) == 0 ? look_rules::util_path(path) : path;
  pv::Picture pic;
  switch (pv::open_picture(file, pv::picture_roots(), pv::kMaxBytes, &pic)) {
  case pv::Refusal::None:
    break;
  case pv::Refusal::BadPath:
    fail(res, 400, "invalid_path", "Give the absolute path of a picture Home shows.");
    return;
  case pv::Refusal::NotFound:
    fail(res, 404, "not_found", "The picture is not there now.");
    return;
  case pv::Refusal::Outside:
    fail(res, 403, "outside", "This file is not in a picture folder.");
    return;
  case pv::Refusal::BadType:
    fail(res, 415, "bad_type", "This file is not a picture.");
    return;
  case pv::Refusal::TooLarge:
    fail(res, 413, "too_large", "This picture is larger than 16 MiB.");
    return;
  }
  res.status = 200;
  res.content_type = pic.type;
  if (std::strcmp(pic.type, pv::kZstdFrame) == 0) { /* a packed texture: unpacked here, only when a picture */
    std::string packed(static_cast<size_t>(pic.size), '\0');
    const bool read_all = pread(pic.fd, packed.data(), packed.size(), 0) == pic.size;
    close(pic.fd);
    const unsigned long long n =
        read_all ? ZSTD_getFrameContentSize(packed.data(), packed.size()) : ZSTD_CONTENTSIZE_ERROR;
    if (n == ZSTD_CONTENTSIZE_ERROR || n == ZSTD_CONTENTSIZE_UNKNOWN || n > pv::kMaxBytes) {
      fail(res, 415, "bad_type", "This file is not a picture.");
      return;
    }
    res.body.resize(static_cast<size_t>(n));
    const size_t got = ZSTD_decompress(res.body.data(), res.body.size(), packed.data(), packed.size());
    const char *type = ZSTD_isError(got) || got != n
                           ? nullptr
                           : pv::picture_type(reinterpret_cast<const unsigned char *>(res.body.data()), got);
    if (!type) {
      res.body.clear();
      fail(res, 415, "bad_type", "This file is not a picture.");
      return;
    }
    res.content_type = type;
    pic.fd = -1;
  }
  res.headers.emplace_back("Cache-Control", "private, max-age=300");
  res.headers.emplace_back("X-Content-Type-Options", "nosniff");
  res.headers.emplace_back("Content-Security-Policy", "default-src 'none'; sandbox");
  if (pic.fd >= 0) {
    res.file_fd = pic.fd;
    res.file_length = pic.size;
  }
}

} // namespace

void register_themes_layout() {
  constexpr unsigned kWrite = Authed | Mutating;
  route(Method::Get, "/api/v1/themes/layout", Authed, get_layout);
  route(Method::Put, "/api/v1/themes/layout", kWrite | Streamed, put_layout);
  route(Method::Get, "/api/v1/themes/layout/tabs", Authed, get_tabs);
  route(Method::Put, "/api/v1/themes/layout/tabs", kWrite, put_tabs);
  route(Method::Get, "/api/v1/themes/games", Authed, get_games);
  route(Method::Get, "/api/v1/themes/preview", Authed, get_preview);
  route(Method::Get, "/api/v1/themes/preview/file", th::preview::kFileGuards, get_preview_file);
}

} // namespace web::api
