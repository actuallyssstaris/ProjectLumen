/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */

/* /api/v1/themes/web: SteamGridDB heroes and motionbgs live wallpapers for a
   theme's wallpapers, fetched by the console (the sites send no CORS
   headers), as Zhi's editor does through zt_sgdb.cpp. Rules (D16): https
   only, three hosts, every redirect hop checked by hand, the SteamGridDB key
   stays on the console and goes to www.steamgriddb.com only, pictures
   proxied buffered (16 MiB, three at once), big files fetched into the
   theme as a job, never streamed through the browser. */
#include "api_common.hpp"
#include "connect/media_rules.hpp"
#include "themes_internal.hpp"
#include "themes_r2_rules.hpp"

#include <onion/log.h>

#include <curl/curl.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

extern "C" {
/* the CA bundle util already embeds (cheats/sync/http_transport_ps5.cpp) */
extern const unsigned char onion_curl_ca_bundle_start[];
extern const unsigned char onion_curl_ca_bundle_end[];
int sceNetInit(void);
}

namespace web::api {
namespace {

namespace th = web::themes;

constexpr const char *kAgent = "Mozilla/5.0 (PlayStation 5) AniketosHEN";
constexpr int kMaxHops = 5;
constexpr long kPageMs = 20000, kJobMs = 120000;
constexpr size_t kMaxPage = 4 * th::kMiB, kMaxProxied = 16 * th::kMiB;
constexpr uint64_t kMaxFetch = 512 * th::kMiB, kKeep = 256 * th::kMiB;

std::string key_path() { return std::string(th::kRoot) + "/steamgrid.key"; }

uint64_t free_bytes(const std::string &path) {
  struct statvfs vfs {};
  if (statvfs(path.c_str(), &vfs) != 0)
    return 0;
  return static_cast<uint64_t>(vfs.f_bavail) * static_cast<uint64_t>(vfs.f_frsize);
}

bool curl_ready() {
  static std::once_flag once;
  static bool ready = false;
  std::call_once(once, [] {
    sceNetInit();
    ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
  });
  return ready;
}

/* ---- one GET, redirects followed by hand ------------------------------------------ */

struct Get {
  std::string url;
  std::string key;              /* SteamGridDB API key: to www.steamgriddb.com only */
  uint64_t max = kMaxPage;
  long timeout_ms = kPageMs;
  std::string *body = nullptr;  /* or */
  int fd = -1;
  std::atomic<uint64_t> *bytes = nullptr, *total = nullptr;
  bool (*size_ok)(uint64_t total) = nullptr; /* the announced size, once */
  /* filled */
  long http = 0;
  std::string error; /* "", not_allowed, too_large, no_space, network, tls, redirects, io, http_<n> */
  /* per hop */
  CURL *curl = nullptr;
  uint64_t got = 0;
  bool sized = false;
};

size_t on_data(char *ptr, size_t size, size_t n, void *user) {
  Get *g = static_cast<Get *>(user);
  const size_t len = size * n;
  long code = 0;
  curl_easy_getinfo(g->curl, CURLINFO_RESPONSE_CODE, &code);
  if (code >= 300 && code < 400)
    return len; /* a redirect's own body: dropped */
  if (!g->sized) {
    g->sized = true;
    curl_off_t total = -1;
    curl_easy_getinfo(g->curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &total);
    if (total > 0) {
      if (static_cast<uint64_t>(total) > g->max) {
        g->error = "too_large";
        return 0;
      }
      if (g->total)
        *g->total = static_cast<uint64_t>(total);
      if (g->size_ok && !g->size_ok(static_cast<uint64_t>(total))) {
        g->error = "no_space";
        return 0;
      }
    }
  }
  if (g->got + len > g->max) {
    g->error = "too_large";
    return 0;
  }
  if (g->body) {
    g->body->append(ptr, len);
  } else {
    for (size_t done = 0; done < len;) {
      const ssize_t k = write(g->fd, ptr + done, len - done);
      if (k <= 0) {
        if (k < 0 && errno == EINTR)
          continue;
        g->error = k < 0 && errno == ENOSPC ? "no_space" : "io";
        return 0;
      }
      done += static_cast<size_t>(k);
    }
  }
  g->got += len;
  if (g->bytes)
    *g->bytes = g->got;
  return len;
}

bool http_get(Get &g) {
  if (!curl_ready()) {
    g.error = "network";
    return false;
  }
  std::string url = g.url;
  for (int hop = 0; hop <= kMaxHops; ++hop) {
    const th::Site site = th::site_of(url);
    if (site == th::Site::None) {
      g.error = "not_allowed";
      return false;
    }
    CURL *c = curl_easy_init();
    if (!c) {
      g.error = "network";
      return false;
    }
    g.curl = c;
    g.got = 0;
    g.sized = false;
    const size_t ca_size = static_cast<size_t>(onion_curl_ca_bundle_end - onion_curl_ca_bundle_start);
    struct curl_blob ca {
      const_cast<unsigned char *>(onion_curl_ca_bundle_start), ca_size, CURL_BLOB_NOCOPY
    };
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_USERAGENT, kAgent);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
#else
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, CURLPROTO_HTTPS);
#endif
    curl_easy_setopt(c, CURLOPT_CAINFO_BLOB, &ca);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 5000L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, g.timeout_ms);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &g);
    struct curl_slist *headers = nullptr;
    if (site == th::Site::SgdbApi && !g.key.empty())
      headers = curl_slist_append(headers, ("Authorization: Bearer " + g.key).c_str());
    if (headers)
      curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    const CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    char *next = nullptr;
    curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &next);
    const std::string location = next ? next : "";
    curl_slist_free_all(headers);
    curl_easy_cleanup(c);
    g.curl = nullptr;
    g.http = code;
    if (rc != CURLE_OK) {
      if (g.error.empty())
        g.error = rc == CURLE_PEER_FAILED_VERIFICATION ? "tls" : "network";
      return false;
    }
    if (code >= 300 && code < 400) {
      if (location.empty()) {
        g.error = "redirects";
        return false;
      }
      url = location; /* checked against the hosts at the top of the loop */
      continue;
    }
    if (code != 200) {
      g.error = "http_" + std::to_string(code);
      return false;
    }
    return true;
  }
  g.error = "redirects";
  return false;
}

/* 502 with what went wrong upstream, in plain English. */
void upstream_fail(Response &res, const Get &g, const char *who) {
  std::string message = std::string(who) + ": ";
  if (g.error == "not_allowed")
    return fail(res, 400, "not_allowed", "Only SteamGridDB and motionbgs.com addresses are fetched.");
  if (g.error == "too_large")
    message += "the answer is too large.";
  else if (g.error == "tls")
    message += "the secure connection failed (is the console's clock right?).";
  else if (g.error == "redirects")
    message += "too many redirects.";
  else if (g.error.compare(0, 5, "http_") == 0)
    message += "HTTP " + g.error.substr(5) + ".";
  else
    message += "the site could not be reached.";
  fail(res, 502, "upstream_failed", message.c_str());
}

/* ---- SteamGridDB key ------------------------------------------------------------- */

std::mutex key_mu;

std::string read_key() {
  std::lock_guard<std::mutex> lock(key_mu);
  char buf[128] = {};
  const int fd = open(key_path().c_str(), O_RDONLY | O_NOFOLLOW);
  if (fd < 0)
    return {};
  const ssize_t k = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  std::string key(buf, k > 0 ? static_cast<size_t>(k) : 0);
  while (!key.empty() && (key.back() == '\n' || key.back() == '\r' || key.back() == ' '))
    key.pop_back();
  return th::sgdb_key_ok(key) ? key : std::string();
}

void key_state(Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "set", !read_key().empty());
  ok(res, data);
}

void get_key(Request &, Response &res) { key_state(res); }

void put_key(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *key = onion_cjson::item(body.get(), "key");
  std::string text = cJSON_IsString(key) ? key->valuestring : "-";
  while (!text.empty() && text.back() == ' ')
    text.pop_back();
  while (!text.empty() && text[0] == ' ')
    text.erase(0, 1);
  if (!text.empty() && !th::sgdb_key_ok(text)) {
    fail(res, 400, "invalid_key", "A SteamGridDB API key is 32 letters and digits (0-9, a-f).");
    return;
  }
  {
    std::lock_guard<std::mutex> lock(key_mu);
    if (text.empty()) {
      unlink(key_path().c_str());
    } else {
      const std::string part = key_path() + ".part";
      const int fd = make_folders(th::kRoot)
                         ? open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600)
                         : -1;
      const bool good = fd >= 0 && fchmod(fd, 0600) == 0 &&
                        write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size()) &&
                        fsync(fd) == 0;
      if (fd >= 0)
        close(fd);
      if (!good || rename(part.c_str(), key_path().c_str()) != 0) {
        unlink(part.c_str());
        fail(res, 500, "io", "The key could not be saved.");
        return;
      }
    }
  }
  key_state(res);
}

/* ---- SteamGridDB --------------------------------------------------------------- */

bool sgdb_json(Response &res, const std::string &url, Json *out) {
  const std::string key = read_key();
  if (key.empty()) {
    fail(res, 400, "no_key", "Add your SteamGridDB API key first.");
    return false;
  }
  std::string body;
  Get g;
  g.url = url;
  g.key = key;
  g.body = &body;
  if (!http_get(g)) {
    if (g.http == 401 || g.http == 403)
      fail(res, 400, "bad_key", "SteamGridDB refused the API key.");
    else
      upstream_fail(res, g, "SteamGridDB");
    return false;
  }
  *out = json(onion_cjson::parse_exact(body.data(), body.size()));
  if (!cJSON_IsObject(out->get())) {
    fail(res, 502, "upstream_failed", "SteamGridDB sent an unreadable answer.");
    return false;
  }
  return true;
}

void sgdb_search(Request &req, Response &res) {
  const auto q = req.query.find("q");
  if (q == req.query.end() || !th::query_ok(q->second)) {
    fail(res, 400, "invalid_query", "Search for a game name (1 to 120 characters).");
    return;
  }
  Json answer = json(nullptr);
  if (!sgdb_json(res, "https://www.steamgriddb.com/api/v2/search/autocomplete/" + th::url_encode(q->second), &answer))
    return;
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  const cJSON *g = nullptr;
  cJSON_ArrayForEach(g, onion_cjson::item(answer.get(), "data")) {
    const cJSON *id = onion_cjson::item(g, "id");
    if (!cJSON_IsNumber(id) || cJSON_GetArraySize(items) >= 30)
      continue;
    cJSON *item = cJSON_CreateObject();
    cJSON_AddNumberToObject(item, "id", id->valuedouble);
    cJSON_AddStringToObject(item, "name", onion_cjson::string_item(g, "name", ""));
    const cJSON *date = onion_cjson::item(g, "release_date");
    if (cJSON_IsNumber(date))
      cJSON_AddNumberToObject(item, "release_date", date->valuedouble);
    cJSON_AddItemToArray(items, item);
  }
  ok(res, data);
}

void sgdb_heroes(Request &req, Response &res) {
  const auto id = req.query.find("id");
  const auto page = req.query.find("page");
  if (id == req.query.end() || !th::digits_only(id->second, 12) ||
      (page != req.query.end() && !th::digits_only(page->second, 4))) {
    fail(res, 400, "invalid_query", "Send ?id=<SteamGridDB game id>&page=<n>.");
    return;
  }
  /* PNG or JPEG: what the console shows as a Home picture */
  std::string url = "https://www.steamgriddb.com/api/v2/heroes/game/" + id->second +
                    "?types=static&mimes=image/png,image/jpeg&nsfw=false&humor=any";
  if (page != req.query.end())
    url += "&page=" + page->second;
  Json answer = json(nullptr);
  if (!sgdb_json(res, url, &answer))
    return;
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  const cJSON *h = nullptr;
  cJSON_ArrayForEach(h, onion_cjson::item(answer.get(), "data")) {
    const char *full = onion_cjson::string_item(h, "url", "");
    const char *thumb = onion_cjson::string_item(h, "thumb", "");
    if (!*th::proxy_type(full) || !cJSON_IsNumber(onion_cjson::item(h, "id")))
      continue; /* only addresses the proxy and the fetch job take */
    cJSON *item = cJSON_CreateObject();
    cJSON_AddNumberToObject(item, "id", onion_cjson::item(h, "id")->valuedouble);
    cJSON_AddStringToObject(item, "url", full);
    cJSON_AddStringToObject(item, "thumb", *th::proxy_type(thumb) ? thumb : full);
    for (const char *k : {"width", "height"}) {
      const cJSON *n = onion_cjson::item(h, k);
      cJSON_AddNumberToObject(item, k, cJSON_IsNumber(n) ? n->valuedouble : 0);
    }
    cJSON_AddStringToObject(item, "mime", onion_cjson::string_item(h, "mime", ""));
    cJSON_AddItemToArray(items, item);
  }
  for (const char *k : {"page", "total", "limit"}) {
    const cJSON *n = onion_cjson::item(answer.get(), k);
    if (cJSON_IsNumber(n))
      cJSON_AddNumberToObject(data, k, n->valuedouble);
  }
  ok(res, data);
}

/* ---- motionbgs ----------------------------------------------------------------- */

void mbg_search(Request &req, Response &res) {
  const auto q = req.query.find("q");
  const auto p = req.query.find("p");
  std::string url;
  if (q != req.query.end() && th::query_ok(q->second))
    url = "https://motionbgs.com/search?q=" + th::url_encode(q->second);
  else if (p != req.query.end() && th::mbg_page_ok(p->second))
    url = "https://motionbgs.com/" + p->second;
  else {
    fail(res, 400, "invalid_query", "Send ?q=<search> or ?p=tag:<name>/<n>/.");
    return;
  }
  std::string html;
  Get g;
  g.url = url;
  g.body = &html;
  if (!http_get(g)) {
    upstream_fail(res, g, "motionbgs.com");
    return;
  }
  const th::MbgPage page = th::parse_mbg(html);
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const th::MbgItem &it : page.items) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", it.id.c_str());
    cJSON_AddStringToObject(item, "title", it.title.c_str());
    cJSON_AddStringToObject(item, "quality", it.quality.c_str());
    cJSON_AddStringToObject(item, "thumb", it.thumb.c_str());
    cJSON_AddStringToObject(item, "preview", it.preview.c_str());
    cJSON_AddStringToObject(item, "page", it.page.c_str());
    cJSON_AddStringToObject(item, "download", ("https://motionbgs.com/dl/hd/" + it.id + "/").c_str());
    cJSON_AddItemToArray(items, item);
  }
  cJSON_AddStringToObject(data, "next", page.next.c_str());
  ok(res, data);
}

/* ---- the picture proxy ---------------------------------------------------------- */

std::atomic<int> proxies{0};

void proxy_image(Request &req, Response &res) {
  const auto u = req.query.find("u");
  const char *type = u == req.query.end() ? "" : th::proxy_type(u->second);
  if (!*type) {
    fail(res, 400, "not_allowed", "Only SteamGridDB pictures and motionbgs.com thumbnails are shown.");
    return;
  }
  if (proxies.fetch_add(1) >= 3) {
    proxies.fetch_sub(1);
    fail(res, 503, "busy", "Three pictures are loading; try again.");
    res.headers.emplace_back("Retry-After", "1");
    return;
  }
  Get g;
  g.url = u->second;
  g.max = kMaxProxied;
  g.body = &res.body;
  const bool good = http_get(g);
  proxies.fetch_sub(1);
  if (!good) {
    res.body.clear();
    upstream_fail(res, g, "Picture");
    return;
  }
  res.content_type = type;
  res.headers.emplace_back("Cache-Control", "private, max-age=86400");
  res.headers.emplace_back("X-Content-Type-Options", "nosniff"); /* F11b */
}

/* ---- fetch jobs: a big file straight into a theme's wallpapers --------------------- */

struct Job {
  std::mutex mu;
  uint32_t id = 0;
  bool running = false;
  std::string state = "idle", theme, file, url, error, temp, dest;
  std::string cover_stem; /* covers fetch: "<TITLE>_<fmt>_<n>", extension from the bytes */
  uint64_t max = 0;
  std::atomic<uint64_t> bytes{0}, total{0};
} job;

cJSON *job_json() { /* job.mu held */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "job", job.id);
  cJSON_AddStringToObject(o, "state", job.state.c_str());
  cJSON_AddStringToObject(o, "theme", job.theme.c_str());
  cJSON_AddStringToObject(o, "file", job.file.c_str());
  cJSON_AddNumberToObject(o, "bytes", static_cast<double>(job.bytes.load()));
  const uint64_t total = job.total.load();
  if (total)
    cJSON_AddNumberToObject(o, "total", static_cast<double>(total));
  else
    cJSON_AddNullToObject(o, "total");
  if (!job.error.empty())
    cJSON_AddStringToObject(o, "error", job.error.c_str());
  return o;
}

std::string job_folder; /* written before the thread starts, read by it */

bool room_for(uint64_t total) { return free_bytes(job_folder) >= total + kKeep; }

void *fetch_thread(void *) {
  std::string url, temp, dest, file, stem;
  uint64_t max = 0;
  {
    std::lock_guard<std::mutex> lock(job.mu);
    url = job.url;
    temp = job.temp;
    dest = job.dest;
    file = job.file;
    stem = job.cover_stem;
    max = job.max;
  }
  std::string error;
  const int fd = open(temp.c_str(), O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
  if (fd < 0) {
    error = "io";
  } else {
    Get g;
    g.url = url;
    g.fd = fd;
    g.max = max;
    g.timeout_ms = kJobMs;
    g.bytes = &job.bytes;
    g.total = &job.total;
    g.size_ok = room_for;
    if (!http_get(g)) {
      error = g.error;
    } else {
      uint8_t head[16] = {};
      const ssize_t k = pread(fd, head, sizeof(head), 0);
      const media_rules::HeadCheck check = media_rules::head_check(th::extension(file));
      if (!stem.empty()) {
        /* Themes r2 covers: the name takes the type the bytes really are */
        const std::string ext =
            k < 12 ? std::string() : th::fetched_ext(head, static_cast<size_t>(k), th::extension(file) == ".mp4");
        if (ext.empty())
          error = "bad_type";
        else if (ext == "convert")
          error = "convert_in_browser";
        else if (fsync(fd) != 0)
          error = "io";
        if (error.empty()) {
          file = stem + ext;
          dest = std::string(th::kCoversDir) + "/" + file;
          struct stat st {};
          if (lstat(dest.c_str(), &st) == 0)
            error = "exists"; /* taken meanwhile: never overwritten */
        }
      } else if (k < 12 || !check || !check(head, static_cast<size_t>(k)))
        error = "bad_type";
      else if (fsync(fd) != 0)
        error = "io";
    }
    close(fd);
  }
  if (error.empty() && rename(temp.c_str(), dest.c_str()) != 0)
    error = "io";
  if (!error.empty())
    unlink(temp.c_str());
  LOG_INFO("[THEMES] fetch %s into %s: %s", file.c_str(), dest.c_str(),
           error.empty() ? "done" : error.c_str());
  {
    std::lock_guard<std::mutex> lock(job.mu);
    job.file = file;
    job.dest = dest;
    job.state = error.empty() ? "done" : "failed";
    job.error = error;
    job.running = false;
  }
  changed("themes");
  return nullptr;
}

void begin_job(Response &res, const std::string &theme, const std::string &file,
               const std::string &url, const std::string &dest, const std::string &tmp,
               const std::string &stem, uint64_t max);

void start_fetch(Request &req, Response &res) {
  std::string name;
  if (!theme_param(req, res, &name))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string url = onion_cjson::string_item(body.get(), "url", "");
  const std::string file = onion_cjson::string_item(body.get(), "file", "");
  if (!th::fetch_source_ok(url)) {
    fail(res, 400, "not_allowed", "Only SteamGridDB pictures and motionbgs.com videos are fetched.");
    return;
  }
  const th::Kind *kind = th::find_kind("wallpapers");
  if (!AkThemes::ValidAssetName(file) || !th::asset_cap(*kind, th::extension(file))) {
    fail(res, 400, "invalid_name", "Name the file like name.mp4, name.png or name.jpg.");
    return;
  }
  const std::string dir = AkThemes::Store::AssetDir(th::kRoot, name, kind->asset);
  const std::string tmp = temp_dir();
  if (dir.empty() || !make_folders(dir) || tmp.empty()) {
    fail(res, 500, "io", "The theme's folder could not be made.");
    return;
  }
  const std::string dest = dir + "/" + file;
  struct stat st {};
  if (lstat(dest.c_str(), &st) == 0 && !onion_cjson::bool_item(body.get(), "replace", false)) {
    fail(res, 409, "exists", "A file with this name exists; send \"replace\": true.");
    return;
  }
  begin_job(res, name, file, url, dest, tmp, "",
            th::extension(file) == ".mp4" ? kMaxFetch : 32 * th::kMiB);
}

/* Starts the one download job (theme wallpaper or, with @stem, a cover);
   answers 202 with the job, or the refusal. */
void begin_job(Response &res, const std::string &theme, const std::string &file,
               const std::string &url, const std::string &dest, const std::string &tmp,
               const std::string &stem, uint64_t max) {
  if (free_bytes(tmp) < kKeep) {
    fail(res, 507, "no_space", "Not enough free space on the console (256 MiB stays free).");
    return;
  }
  cJSON *data = nullptr;
  {
    std::lock_guard<std::mutex> lock(job.mu);
    if (job.running) {
      fail(res, 409, "busy", "Another download runs; wait for it.");
      return;
    }
    job.running = true;
    ++job.id;
    job.state = "running";
    job.theme = theme;
    job.file = file;
    job.url = url;
    job.error.clear();
    job.dest = dest;
    job.temp = tmp + "/fetch-" + std::to_string(job.id) + ".part";
    job.cover_stem = stem;
    job.max = max;
    job.bytes = 0;
    job.total = 0;
    job_folder = tmp;
    data = job_json();
  }
  pthread_t thread;
  if (pthread_create(&thread, nullptr, fetch_thread, nullptr) != 0) {
    cJSON_Delete(data);
    std::lock_guard<std::mutex> lock(job.mu);
    job.running = false;
    job.state = "failed";
    job.error = "thread";
    fail(res, 500, "thread_failed", "The download could not be started.");
    return;
  }
  pthread_detach(thread);
  ok(res, data, 202);
}

/* ---- Themes r2: SteamGridDB pictures per format and covers fetch ------------------- */

/* GET /themes/web/sgdb/grids?id=&fmt=&page=&anim= */
void sgdb_grids(Request &req, Response &res) {
  const auto id = req.query.find("id");
  const auto fmt = req.query.find("fmt");
  const auto page = req.query.find("page");
  const auto anim = req.query.find("anim");
  const std::string page_text = page == req.query.end() ? std::string() : page->second;
  const bool animated = anim != req.query.end() && anim->second == "1";
  const std::string url =
      id == req.query.end() || fmt == req.query.end() || !th::digits_only(id->second, 12) ||
              (!page_text.empty() && !th::digits_only(page_text, 4))
          ? std::string()
          : th::sgdb_grid_url(id->second, fmt->second, page_text, animated);
  if (url.empty()) {
    fail(res, 400, "invalid_query", "Send ?id=<SteamGridDB game id>&fmt=1x1|2x3|92x43|16x9|logo&page=<n>&anim=0|1.");
    return;
  }
  Json answer = json(nullptr);
  if (!sgdb_json(res, url, &answer))
    return;
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "data");
  const cJSON *h = nullptr;
  cJSON_ArrayForEach(h, onion_cjson::item(answer.get(), "data")) {
    const char *full = onion_cjson::string_item(h, "url", "");
    const char *thumb = onion_cjson::string_item(h, "thumb", "");
    if (!*th::proxy_type(full) || !cJSON_IsNumber(onion_cjson::item(h, "id")))
      continue; /* only addresses the proxy and the fetch job take */
    const std::string mime = onion_cjson::string_item(h, "mime", "");
    cJSON *item = cJSON_CreateObject();
    cJSON_AddNumberToObject(item, "id", onion_cjson::item(h, "id")->valuedouble);
    cJSON_AddStringToObject(item, "url", full);
    cJSON_AddStringToObject(item, "thumb", *th::proxy_type(thumb) ? thumb : full);
    for (const char *k : {"width", "height"}) {
      const cJSON *n = onion_cjson::item(h, k);
      cJSON_AddNumberToObject(item, k, cJSON_IsNumber(n) ? n->valuedouble : 0);
    }
    cJSON_AddStringToObject(item, "mime", mime.c_str());
    cJSON_AddBoolToObject(item, "animated", animated || mime == "image/webp" || mime == "image/gif");
    cJSON_AddItemToArray(items, item);
  }
  for (const char *k : {"page", "total"}) {
    const cJSON *n = onion_cjson::item(answer.get(), k);
    if (cJSON_IsNumber(n))
      cJSON_AddNumberToObject(data, k, n->valuedouble);
  }
  ok(res, data);
}

/* POST /themes/covers/fetch {url, title, fmt}: into covers/ as the next free
   <TITLE>_<fmt>_<n>, the extension from the bytes. */
void start_cover_fetch(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string url = onion_cjson::string_item(body.get(), "url", "");
  const std::string title = th::title_id(onion_cjson::string_item(body.get(), "title", ""));
  const std::string fmt = onion_cjson::string_item(body.get(), "fmt", "");
  if (title.empty() || !AkThemes::Layout::ValidCoverName(th::cover_prefix(title, fmt) + "1.png")) {
    fail(res, 400, "invalid_cover", "Send a title id and a format (1x1, 2x3, 92x43, 16x9 or logo).");
    return;
  }
  const std::string ext = th::cover_fetch_ext(url, fmt);
  if (ext == "convert") {
    fail(res, 415, "convert_in_browser",
         "This picture is animated or WebP; the page converts it and uploads the result.");
    return;
  }
  if (ext.empty()) {
    fail(res, 400, "not_allowed",
         "Only SteamGridDB pictures (.png/.jpg) and motionbgs.com videos (16x9) are fetched.");
    return;
  }
  const std::string tmp = temp_dir();
  if (!make_folders(th::kCoversDir) || tmp.empty()) {
    fail(res, 500, "io", "The covers folder could not be made.");
    return;
  }
  const int n = th::next_cover_n(AkThemes::Layout::CoverFiles(th::kDataRoot), title, fmt);
  if (!n) {
    fail(res, 409, "full", "This game has 999 pictures of this format; delete some first.");
    return;
  }
  const std::string stem = th::cover_prefix(title, fmt) + std::to_string(n);
  begin_job(res, "", stem + ext, url, std::string(th::kCoversDir) + "/" + stem + ext, tmp, stem,
            ext == ".mp4" ? 256 * th::kMiB : 16 * th::kMiB);
}

void fetch_status(Request &req, Response &res) {
  const auto it = req.params.find("job");
  std::lock_guard<std::mutex> lock(job.mu);
  if (it == req.params.end() || it->second != std::to_string(job.id) || !job.id) {
    fail(res, 404, "not_found", "No such download.");
    return;
  }
  ok(res, job_json());
}

} // namespace

void register_themes_web() {
  constexpr unsigned kWrite = Authed | Mutating;
  /* Themes r2: every new route is registered here (contract r2, 5) */
  clean_util_temp();
  register_themes_layout();
  register_themes_covers();
  route(Method::Get, "/api/v1/themes/web/sgdb/grids", Authed, sgdb_grids);
  route(Method::Post, "/api/v1/themes/covers/fetch", kWrite, start_cover_fetch);
  route(Method::Get, "/api/v1/themes/web/key", Authed, get_key);
  route(Method::Put, "/api/v1/themes/web/key", kWrite, put_key);
  route(Method::Get, "/api/v1/themes/web/sgdb/search", Authed, sgdb_search);
  route(Method::Get, "/api/v1/themes/web/sgdb/heroes", Authed, sgdb_heroes);
  route(Method::Get, "/api/v1/themes/web/mbg/search", Authed, mbg_search);
  route(Method::Get, "/api/v1/themes/web/img", Authed, proxy_image);
  route(Method::Post, "/api/v1/themes/{name}/assets/wallpapers/fetch", kWrite, start_fetch);
  route(Method::Get, "/api/v1/themes/fetch/{job}", Authed, fetch_status);
}

} // namespace web::api
