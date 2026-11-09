/* The embedded site: exact path lookup in the table, nothing from disk. */
#include "connect/server_internal.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace web {
namespace {

std::atomic<unsigned> page_loads{0}; /* index.html served */

std::string_view extension(std::string_view name) {
  const size_t dot = name.rfind('.');
  return dot == std::string_view::npos || name.find('/', dot) != std::string_view::npos
             ? std::string_view{}
             : name.substr(dot);
}

bool ext_is(std::string_view ext, const char *want) {
  return ext.size() == std::strlen(want) && strncasecmp(ext.data(), want, ext.size()) == 0;
}

/* FNV-1a of the bytes; computed per request, the files are small. */
std::string etag_of(const SiteFile &f) {
  uint64_t h = 1469598103934665603ULL;
  for (uint64_t i = 0; i < *f.size; ++i)
    h = (h ^ f.data[i]) * 1099511628211ULL;
  char out[24];
  std::snprintf(out, sizeof(out), "\"%016llx\"", static_cast<unsigned long long>(h));
  return out;
}

} // namespace

const SiteFile *site_find(const SiteFile *table, std::string_view decoded_path) {
  if (decoded_path.empty() || decoded_path.front() != '/')
    return nullptr;
  std::string_view name = decoded_path.substr(1);
  if (name.empty())
    name = "index.html";
  for (const SiteFile *f = table; f->name; ++f)
    if (name == f->name)
      return f;
  return nullptr;
}

const char *mime_of(std::string_view name) {
  static const struct {
    const char *ext, *type;
  } kTypes[] = {{".html", "text/html; charset=utf-8"},
                {".css", "text/css; charset=utf-8"},
                {".js", "text/javascript; charset=utf-8"},
                {".mjs", "text/javascript; charset=utf-8"},
                {".json", "application/json"},
                {".webmanifest", "application/manifest+json"},
                {".png", "image/png"},
                {".webp", "image/webp"},
                {".svg", "image/svg+xml"},
                {".ico", "image/x-icon"},
                {".woff2", "font/woff2"},
                {".ttf", "font/ttf"},
                {".txt", "text/plain; charset=utf-8"}};
  const std::string_view ext = extension(name);
  for (const auto &t : kTypes)
    if (ext_is(ext, t.ext))
      return t.type;
  return "application/octet-stream";
}

/* Pages and code revalidate (ETag) so an update shows at once; fonts and
   icons never change between releases. Locale files are fetched as
   i18n/<locale>.json?v=<HEN version> (js/i18n.js), so a new release is a new URL. */
const char *cache_of(std::string_view name) {
  if (name.substr(0, 5) == "i18n/")
    return "public, max-age=86400";
  const std::string_view ext = extension(name);
  for (const char *still : {".woff2", ".ttf", ".png", ".webp", ".svg", ".ico"})
    if (ext_is(ext, still))
      return "public, max-age=86400";
  return "no-cache";
}

bool serve_static(const Request &req, Response &res) {
  std::string decoded;
  if (!url_decode(req.path, decoded, false))
    return false;
  const SiteFile *f = site_find(kSiteFiles, decoded);
  if (!f)
    return false;
  if (std::string_view(f->name) == "index.html")
    ++page_loads;
  const std::string etag = etag_of(*f);
  res.content_type = mime_of(f->name);
  res.headers.emplace_back("Cache-Control", cache_of(f->name));
  res.headers.emplace_back("ETag", etag);
  const auto inm = req.headers.find("if-none-match");
  if (inm != req.headers.end() && inm->second.find(etag) != std::string::npos) {
    res.status = 304;
    res.content_type.clear();
    return true;
  }
  res.status = 200;
  res.body.assign(reinterpret_cast<const char *>(f->data), static_cast<size_t>(*f->size));
  return true;
}

unsigned site_page_loads() { return page_loads.load(); }
void site_reset_page_loads() { page_loads = 0; }

} // namespace web
