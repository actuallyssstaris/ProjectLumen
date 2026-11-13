/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */

/* Themes in Connect (/api/v1/themes, themes*.cpp): the pure rules the routes
   use, kept apart from the server so the host tests can check them
   (util/tests/test_themes_api.cpp). The allowed hosts follow Zhi's
   zt_sgdb.cpp; the motionbgs page reading follows his editor's mbParse; the
   pack rules follow his editor's packUsed and zt_install.cpp. */
#pragma once

#include "aniketos_themes/theme_store.hpp"
#include "aniketos_themes/ztheme.hpp"

#include "connect/http.hpp"

#include <onion/distribution.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace web::themes {

constexpr const char *kRoot = ONION_DIST_DATA_ROOT "/themes";
constexpr const char *kDataRoot = ONION_DIST_DATA_ROOT;
constexpr const char *kAvatarDir = ONION_DIST_DATA_ROOT "/ShellUI/avatars";
constexpr uint64_t kMiB = 1024ull * 1024ull;
constexpr uint64_t kGiB = 1024ull * kMiB;

/* ---- names ----------------------------------------------------------------- */

/* Theme names that collide with a fixed route (/themes/fields, /themes/log,
   /themes/layout, ...): the shared list, also used by the ZhiThemes import. */
inline bool reserved_name(std::string_view name) { return AkThemes::ReservedThemeName(name); }

inline bool usable_theme_name(std::string_view name) {
  return AkThemes::ValidThemeName(name) && !reserved_name(name);
}

inline bool name_char(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
         c == '.' || c == '-' || c == '_';
}

/* Any text as a theme name: other characters become '_', no leading '.' or
   '-', at most 40; "" when nothing usable is left. */
inline std::string safe_theme_name(std::string_view raw) {
  std::string out;
  for (const char c : raw) {
    if (out.size() >= 40)
      break;
    out += name_char(c) ? c : '_';
  }
  while (!out.empty() && (out[0] == '.' || out[0] == '-'))
    out.erase(0, 1);
  bool letters = false;
  for (const char c : out)
    letters |= c != '_' && c != '.' && c != '-';
  if (!letters)
    return {};
  if (reserved_name(out))
    out += "-theme";
  return usable_theme_name(out) ? out : std::string();
}

/* An asset file name as the theme folders take it (ValidAssetName): other
   characters become '_', no leading '.', at most 80 bytes with the
   extension kept; "" when nothing usable is left. */
inline std::string safe_asset_name(std::string_view raw) {
  const size_t slash = raw.find_last_of("/\\");
  if (slash != std::string_view::npos)
    raw.remove_prefix(slash + 1);
  std::string out;
  for (const char c : raw)
    out += name_char(c) ? c : '_';
  while (!out.empty() && out[0] == '.')
    out.erase(0, 1);
  if (out.size() > 80) {
    const size_t dot = out.find_last_of('.');
    const std::string ext = dot != std::string::npos && out.size() - dot <= 8 ? out.substr(dot) : "";
    out = out.substr(0, 80 - ext.size()) + ext;
  }
  return AkThemes::ValidAssetName(out) ? out : std::string();
}

inline std::string lower(std::string_view text) {
  std::string out(text);
  for (char &c : out)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  return out;
}

inline std::string extension(std::string_view name) {
  const size_t dot = name.find_last_of('.');
  return dot == std::string_view::npos ? std::string() : lower(name.substr(dot));
}

/* ---- asset kinds ------------------------------------------------------------- */

struct Kind {
  const char *name;
  AkThemes::Asset asset;
  bool writable; /* avatars are personal and read only here */
};

constexpr Kind kKinds[] = {
    {"wallpapers", AkThemes::Asset::Wallpapers, true},
    {"icons", AkThemes::Asset::Icons, true},
    {"fonts", AkThemes::Asset::Fonts, true},
    {"avatars", AkThemes::Asset::Avatars, false},
};

inline const Kind *find_kind(std::string_view name) {
  for (const Kind &kind : kKinds)
    if (name == kind.name)
      return &kind;
  return nullptr;
}

/* The largest file of extension @ext a kind takes, 0 when it takes none:
   wallpapers .mp4 4 GiB, .png/.jpg/.jpeg 32 MiB; icons .png 8 MiB; fonts
   .ttf/.otf 32 MiB. */
inline uint64_t asset_cap(const Kind &kind, std::string_view ext) {
  switch (kind.asset) {
  case AkThemes::Asset::Wallpapers:
    if (ext == ".mp4")
      return 4 * kGiB;
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" ? 32 * kMiB : 0;
  case AkThemes::Asset::Icons:
    return ext == ".png" ? 8 * kMiB : 0;
  case AkThemes::Asset::Fonts:
    return ext == ".ttf" || ext == ".otf" ? 32 * kMiB : 0;
  default:
    return 0;
  }
}

/* Content-Type of a served asset, "" = not served. */
inline const char *asset_type(std::string_view name) {
  const std::string ext = extension(name);
  if (ext == ".mp4")
    return "video/mp4";
  if (ext == ".png")
    return "image/png";
  if (ext == ".jpg" || ext == ".jpeg")
    return "image/jpeg";
  if (ext == ".gif")
    return "image/gif";
  if (ext == ".webp")
    return "image/webp";
  if (ext == ".ttf")
    return "font/ttf";
  if (ext == ".otf")
    return "font/otf";
  return "";
}

/* ---- title ids and keys ------------------------------------------------------ */

/* A title id upper-cased ("ppsa01234" -> "PPSA01234"), "" when it is none. */
inline std::string title_id(std::string_view raw) {
  std::string id(raw);
  for (char &c : id)
    if (c >= 'a' && c <= 'z')
      c = static_cast<char>(c - 'a' + 'A');
  return AkThemes::ValidTitleId(id) ? id : std::string();
}

/* A SteamGridDB API key: 32 hex digits. */
inline bool sgdb_key_ok(std::string_view key) {
  if (key.size() != 32)
    return false;
  for (const char c : key)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
      return false;
  return true;
}

inline bool digits_only(std::string_view text, size_t max) {
  if (text.empty() || text.size() > max)
    return false;
  for (const char c : text)
    if (c < '0' || c > '9')
      return false;
  return true;
}

/* ---- outbound addresses (D16) -------------------------------------------------- */

/* The host of an https:// address, lower case; "" when the address is not
   plain https (other schemes, user info, a port, odd characters). */
inline std::string https_host(std::string_view url) {
  constexpr std::string_view kScheme = "https://";
  if (url.size() > 2048 || url.substr(0, kScheme.size()) != kScheme)
    return {};
  for (const char c : url)
    if (static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7f ||
        c == '\\')
      return {};
  const std::string_view rest = url.substr(kScheme.size());
  const std::string_view host = rest.substr(0, rest.find_first_of("/?#"));
  if (host.empty() || host.size() > 253)
    return {};
  for (const char c : host)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
          c == '.' || c == '-'))
      return {}; /* '@' (user info), ':' (port), '%' ... */
  return lower(host);
}

/* The path of an https:// address ("/" when it has none), query cut off. */
inline std::string url_path(std::string_view url) {
  const size_t at = url.find('/', 8);
  if (at == std::string_view::npos)
    return "/";
  const std::string_view path = url.substr(at);
  return std::string(path.substr(0, path.find_first_of("?#")));
}

enum class Site { None, SgdbApi, SgdbCdn, Motionbgs };

/* www.steamgriddb.com, cdn<digits>.steamgriddb.com or motionbgs.com, over
   https (Zhi's zt_sgdb.cpp allowed()). Every redirect hop is checked again. */
inline Site site_of(std::string_view url) {
  const std::string host = https_host(url);
  if (host == "www.steamgriddb.com")
    return Site::SgdbApi;
  if (host == "motionbgs.com")
    return Site::Motionbgs;
  constexpr std::string_view kTail = ".steamgriddb.com";
  if (host.size() > 3 + kTail.size() && host.compare(0, 3, "cdn") == 0 &&
      host.compare(host.size() - kTail.size(), kTail.size(), kTail) == 0) {
    for (size_t i = 3; i < host.size() - kTail.size(); ++i)
      if (host[i] < '0' || host[i] > '9')
        return Site::None;
    return Site::SgdbCdn;
  }
  return Site::None;
}

inline bool allowed_url(std::string_view url) { return site_of(url) != Site::None; }

inline bool ends_with(std::string_view text, std::string_view tail) {
  return text.size() >= tail.size() && text.substr(text.size() - tail.size()) == tail;
}

/* A picture or preview the image proxy hands on, with its type ("" = no):
   SteamGridDB CDN pictures, motionbgs thumbnails (/i/c/) and small preview
   videos (/media/<id>/<name>.960x540.mp4). */
inline const char *proxy_type(std::string_view url) {
  const Site site = site_of(url);
  const std::string path = lower(url_path(url));
  if (path.find("..") != std::string::npos)
    return "";
  if (site == Site::SgdbCdn) {
    if (ends_with(path, ".png"))
      return "image/png";
    if (ends_with(path, ".jpg") || ends_with(path, ".jpeg"))
      return "image/jpeg";
    if (ends_with(path, ".webp"))
      return "image/webp";
    if (ends_with(path, ".gif"))
      return "image/gif";
    return "";
  }
  if (site == Site::Motionbgs) {
    if (path.compare(0, 5, "/i/c/") == 0) {
      if (ends_with(path, ".jpg"))
        return "image/jpeg";
      if (ends_with(path, ".webp"))
        return "image/webp";
      return "";
    }
    if (path.compare(0, 7, "/media/") == 0 && ends_with(path, ".960x540.mp4"))
      return "video/mp4";
  }
  return "";
}

/* What a fetch job may download into a theme's wallpapers: SteamGridDB CDN
   pictures (.png/.jpg) and motionbgs videos (/dl/hd/<id>/ or /media/...mp4). */
inline bool fetch_source_ok(std::string_view url) {
  const Site site = site_of(url);
  const std::string path = lower(url_path(url));
  if (path.find("..") != std::string::npos)
    return false;
  if (site == Site::SgdbCdn)
    return ends_with(path, ".png") || ends_with(path, ".jpg") || ends_with(path, ".jpeg");
  if (site == Site::Motionbgs) {
    constexpr std::string_view kDl = "/dl/hd/";
    if (path.compare(0, kDl.size(), kDl) == 0) {
      std::string_view id = std::string_view(path).substr(kDl.size());
      if (!id.empty() && id.back() == '/')
        id.remove_suffix(1);
      return digits_only(id, 10);
    }
    return path.compare(0, 7, "/media/") == 0 && ends_with(path, ".mp4");
  }
  return false;
}

/* The search text as one URL part: unreserved characters kept, the rest %XX. */
inline std::string url_encode(std::string_view text) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (const char c : text) {
    const unsigned char u = static_cast<unsigned char>(c);
    if ((u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9') ||
        u == '-' || u == '.' || u == '_' || u == '~') {
      out += c;
    } else {
      out += '%';
      out += kHex[u >> 4];
      out += kHex[u & 15];
    }
  }
  return out;
}

/* A search text: 1..120 bytes, no control characters. */
inline bool query_ok(std::string_view q) {
  if (q.empty() || q.size() > 120)
    return false;
  for (const char c : q)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
      return false;
  return true;
}

/* Another page of a motionbgs tag: "tag:<name>/<n>/" (Zhi's /mbg/page rule). */
inline bool mbg_page_ok(std::string_view page) {
  if (page.size() <= 4 || page.size() >= 160 || page.substr(0, 4) != "tag:" ||
      page.find("..") != std::string_view::npos)
    return false;
  for (const char c : page)
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
          c == ':' || c == '/' || c == '-' || c == '_' || c == '.'))
      return false;
  return true;
}

/* ---- motionbgs pages: read on the console, only these fields reach the browser */

struct MbgItem {
  std::string id, title, quality, thumb, preview, page;
};
struct MbgPage {
  std::vector<MbgItem> items;
  std::string next; /* "tag:<name>/<n>/" or "" */
};

namespace mbg_detail {

inline bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

inline bool iequal(std::string_view a, std::string_view b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    char x = a[i], y = b[i];
    if (x >= 'A' && x <= 'Z')
      x = static_cast<char>(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z')
      y = static_cast<char>(y - 'A' + 'a');
    if (x != y)
      return false;
  }
  return true;
}

/* The end of the tag starting at @at ('<'): the index after its '>' (quotes
   respected), npos when it never ends. */
inline size_t tag_end(std::string_view html, size_t at) {
  char quote = 0;
  for (size_t i = at + 1; i < html.size(); ++i) {
    const char c = html[i];
    if (quote) {
      if (c == quote)
        quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '>') {
      return i + 1;
    }
  }
  return std::string_view::npos;
}

/* An attribute of one tag's text ("<a href=/x title=\"y\">"), quoted or not. */
inline bool attr(std::string_view tag, std::string_view name, std::string *out) {
  size_t i = 1;
  while (i < tag.size() && !space(tag[i]) && tag[i] != '>')
    ++i; /* the tag name */
  while (i < tag.size()) {
    while (i < tag.size() && (space(tag[i]) || tag[i] == '/'))
      ++i;
    if (i >= tag.size() || tag[i] == '>')
      return false;
    const size_t n0 = i;
    while (i < tag.size() && !space(tag[i]) && tag[i] != '=' && tag[i] != '>')
      ++i;
    const std::string_view key = tag.substr(n0, i - n0);
    while (i < tag.size() && space(tag[i]))
      ++i;
    std::string_view value;
    if (i < tag.size() && tag[i] == '=') {
      ++i;
      while (i < tag.size() && space(tag[i]))
        ++i;
      if (i < tag.size() && (tag[i] == '"' || tag[i] == '\'')) {
        const char q = tag[i++];
        const size_t v0 = i;
        while (i < tag.size() && tag[i] != q)
          ++i;
        value = tag.substr(v0, i - v0);
        if (i < tag.size())
          ++i;
      } else {
        const size_t v0 = i;
        while (i < tag.size() && !space(tag[i]) && tag[i] != '>')
          ++i;
        value = tag.substr(v0, i - v0);
      }
    }
    if (key.empty())
      return false; /* a stray character: give up rather than loop */
    if (iequal(key, name)) {
      *out = std::string(value);
      return true;
    }
  }
  return false;
}

/* &amp; &lt; &gt; &quot; &#39; &#NN; &#xNN; (ASCII only), the rest as is. */
inline std::string decode(std::string_view text) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '&') {
      out += text[i];
      continue;
    }
    const size_t semi = text.find(';', i);
    if (semi == std::string_view::npos || semi - i > 8) {
      out += '&';
      continue;
    }
    const std::string_view ent = text.substr(i + 1, semi - i - 1);
    char c = 0;
    if (ent == "amp")
      c = '&';
    else if (ent == "lt")
      c = '<';
    else if (ent == "gt")
      c = '>';
    else if (ent == "quot")
      c = '"';
    else if (ent == "apos")
      c = '\'';
    else if (ent.size() > 1 && ent[0] == '#') {
      unsigned v = 0;
      const bool hex = ent[1] == 'x' || ent[1] == 'X';
      bool good = ent.size() > (hex ? 2u : 1u);
      for (size_t k = hex ? 2 : 1; good && k < ent.size(); ++k) {
        const char d = ent[k];
        const int digit = d >= '0' && d <= '9' ? d - '0'
                          : hex && d >= 'a' && d <= 'f' ? d - 'a' + 10
                          : hex && d >= 'A' && d <= 'F' ? d - 'A' + 10
                                                        : -1;
        good = digit >= 0 && v < 0x10000;
        v = v * (hex ? 16 : 10) + static_cast<unsigned>(digit < 0 ? 0 : digit);
      }
      if (good && v >= 0x20 && v < 0x7f)
        c = static_cast<char>(v);
    }
    if (!c) {
      out += '&';
      continue;
    }
    out += c;
    i = semi;
  }
  return out;
}

/* Spaces squeezed, ends trimmed. */
inline std::string squeeze(std::string_view text) {
  std::string out;
  for (const char c : text) {
    if (space(c)) {
      if (!out.empty() && out.back() != ' ')
        out += ' ';
    } else {
      out += c;
    }
  }
  while (!out.empty() && out.back() == ' ')
    out.pop_back();
  return out;
}

/* The text inside the first element whose class list has @cls, tags dropped. */
inline std::string class_text(std::string_view inner, std::string_view cls) {
  for (size_t at = inner.find('<'); at != std::string_view::npos; at = inner.find('<', at + 1)) {
    const size_t end = tag_end(inner, at);
    if (end == std::string_view::npos)
      return {};
    std::string value;
    if (inner.substr(at, 2) != "</" && attr(inner.substr(at, end - at), "class", &value)) {
      for (size_t p = 0; p <= value.size();) {
        size_t q = p;
        while (q < value.size() && !space(value[q]))
          ++q;
        if (std::string_view(value).substr(p, q - p) == cls) {
          const size_t stop = inner.find('<', end);
          return squeeze(decode(inner.substr(end, (stop == std::string_view::npos ? inner.size() : stop) - end)));
        }
        p = q + 1;
      }
    }
  }
  return {};
}

inline bool path_chars(std::string_view s) {
  for (const char c : s)
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
          c == '/' || c == '-' || c == '_' || c == '.'))
      return false;
  return true;
}

} // namespace mbg_detail

/* The wallpapers of a motionbgs search or tag page (Zhi's mbParse): every
   link holding a .ttl title and an /i/c/.../media/<id>/ thumbnail, at most
   @max, each id once; and the "Next" link of a tag page. */
inline MbgPage parse_mbg(std::string_view html, size_t max = 60) {
  using namespace mbg_detail;
  constexpr std::string_view kSite = "https://motionbgs.com";
  MbgPage page;
  std::vector<std::string> seen;
  size_t at = 0;
  while ((at = html.find('<', at)) != std::string_view::npos) {
    if (at + 2 >= html.size() || !(html[at + 1] == 'a' || html[at + 1] == 'A') ||
        !space(html[at + 2])) {
      ++at;
      continue;
    }
    const size_t open_end = tag_end(html, at);
    if (open_end == std::string_view::npos)
      break;
    size_t close = html.find("</a>", open_end);
    if (close == std::string_view::npos)
      close = html.find("</A>", open_end);
    if (close == std::string_view::npos)
      break;
    std::string href;
    attr(html.substr(at, open_end - at), "href", &href);
    const std::string_view inner = html.substr(open_end, close - open_end);
    at = close + 4;
    if (href.size() > 1 && href.size() < 160 && href[0] == '/' && href.compare(1, 4, "tag:") == 0) {
      std::string text = lower(squeeze(decode(inner)));
      if (text.find("next") != std::string::npos && mbg_page_ok(href.substr(1)))
        page.next = href.substr(1);
      continue;
    }
    const std::string title = class_text(inner, "ttl");
    if (title.empty() || page.items.size() >= max)
      continue;
    const size_t img = inner.find("<img");
    if (img == std::string_view::npos)
      continue;
    const size_t img_end = tag_end(inner, img);
    std::string src;
    if (img_end == std::string_view::npos ||
        !attr(inner.substr(img, img_end - img), "src", &src) ||
        src.compare(0, 5, "/i/c/") != 0 || src.size() > 220 || !path_chars(src) ||
        src.find("..") != std::string::npos)
      continue;
    const size_t media = src.find("/media/");
    if (media == std::string::npos)
      continue;
    const size_t id_end = src.find('/', media + 7);
    const std::string id = id_end == std::string::npos ? "" : src.substr(media + 7, id_end - media - 7);
    if (!digits_only(id, 10))
      continue;
    bool dup = false;
    for (const std::string &s : seen)
      dup |= s == id;
    if (dup)
      continue;
    seen.push_back(id);
    std::string slug = href.size() > 1 && href[0] == '/' ? href.substr(1) : std::string();
    size_t cut = 0;
    while (cut < slug.size() && name_char(slug[cut]))
      ++cut;
    slug.resize(cut);
    MbgItem item;
    item.id = id;
    item.title = title.substr(0, 120);
    item.quality = class_text(inner, "frm").substr(0, 16);
    item.thumb = std::string(kSite) + src;
    item.preview = slug.empty() ? std::string()
                                : std::string(kSite) + "/media/" + id + "/" + slug + ".960x540.mp4";
    item.page = slug.empty() ? std::string() : std::string(kSite) + "/" + slug;
    page.items.push_back(std::move(item));
  }
  return page;
}

/* ---- packs (.zip, 5.2) ------------------------------------------------------------ */

constexpr size_t kMaxPackEntries = 512;
constexpr uint64_t kMaxPackSize = 4 * kGiB;
constexpr uint64_t kMaxPackInfo = 64 * 1024;

/* An entry over 1 MiB whose uncompressed / compressed ratio exceeds 200 is
   refused (a zip bomb). */
inline bool ratio_ok(uint64_t compressed, uint64_t uncompressed) {
  if (uncompressed <= kMiB)
    return true;
  return compressed > 0 && uncompressed / compressed <= 200 &&
         !(uncompressed / compressed == 200 && uncompressed % compressed);
}

enum class EntryUse { Theme, Info, Asset, Skip, Refuse };

struct PackEntry {
  EntryUse use = EntryUse::Skip;
  const Kind *kind = nullptr; /* Asset */
  std::string file;           /* Asset: the safe file name */
  std::string original;       /* Asset: the name in the pack */
  std::string why;            /* Refuse: plain English */
};

/* One zip entry: name as written, folder flag, the file type from its
   attributes (S_IFMT bits, 0 = none), method (0 stored, 8 deflated), sizes. */
inline PackEntry classify_entry(std::string_view name, bool dir, unsigned mode_type,
                                unsigned method, uint64_t compressed, uint64_t size) {
  PackEntry e;
  const auto refuse = [&](const char *why) {
    e.use = EntryUse::Refuse;
    e.why = why;
    return e;
  };
  if (name.empty() || name.size() > 512)
    return refuse("An entry has no name or too long a name.");
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f || c == '\\')
      return refuse("An entry name has a backslash or a control character.");
  if (name[0] == '/' || (name.size() > 1 && name[1] == ':'))
    return refuse("An entry has an absolute path.");
  for (size_t p = 0; p <= name.size();) {
    const size_t q = name.find('/', p);
    const std::string_view part = name.substr(p, (q == std::string_view::npos ? name.size() : q) - p);
    if (part == "..")
      return refuse("An entry leaves the pack's folder (\"..\").");
    if (q == std::string_view::npos)
      break;
    p = q + 1;
  }
  /* S_IFLNK 0120000, S_IFREG 0100000, S_IFDIR 0040000 */
  if (mode_type && mode_type != 0100000 && mode_type != 0040000)
    return refuse("The pack holds a link or a device file.");
  if (dir || name.back() == '/')
    return e; /* folders: skipped */
  if (method != 0 && method != 8)
    return refuse("An entry is packed with a method other than stored or deflated.");
  if (!ratio_ok(compressed, size))
    return refuse("An entry unpacks to far more than its packed size.");
  if (name == "theme.ztheme") {
    if (size > AkThemes::kMaxThemeFile)
      return refuse("theme.ztheme is larger than 2 MiB.");
    e.use = EntryUse::Theme;
    return e;
  }
  if (name == "zhitheme.json") {
    if (size > kMaxPackInfo)
      return e;
    e.use = EntryUse::Info;
    return e;
  }
  constexpr std::string_view kAssets = "assets/";
  if (name.substr(0, kAssets.size()) != kAssets)
    return e;
  const std::string_view rest = name.substr(kAssets.size());
  const size_t slash = rest.find('/');
  if (slash == std::string_view::npos || rest.find('/', slash + 1) != std::string_view::npos)
    return e;
  const Kind *kind = find_kind(rest.substr(0, slash));
  if (!kind || !kind->writable)
    return e;
  const std::string_view file = rest.substr(slash + 1);
  const uint64_t cap = asset_cap(*kind, extension(file));
  if (!cap || size > cap)
    return e;
  const std::string safe = safe_asset_name(file);
  if (safe.empty() || asset_cap(*kind, extension(safe)) == 0)
    return e;
  e.use = EntryUse::Asset;
  e.kind = kind;
  e.file = safe;
  e.original = std::string(file);
  return e;
}

/* Zhi's packUsed: a picture or video field goes into a pack only when the
   theme shows it (a wallpaper left in a switched-off field stays out). */
inline bool pack_used(const AkThemes::Theme &theme, std::string_view key) {
  const auto on = [&](std::string_view k) { return theme.Bool(k); };
  if (key == "wallpaper" || key == "aniketos_wallpaperPicture")
    return on("wallpaperOn");
  if (key == "aniketos_shellBgImage")
    return on("aniketos_shellBgImageOn");
  if (key == "bgOverlay")
    return on("bgOverlayOn");
  if (key == "homeMusic")
    return on("homeMusicOn");
  if (key == "sysBg")
    return on("sysOn") && on("sysBgOn") && !on("sysBgWallpaper");
  if (key == "particlesImage")
    return on("particlesOn") && theme.Str("particlesStyle").empty();
  for (const char *button : {"powerBtn", "trophyBtn", "padInfo"})
    if (key == std::string(button) + "Icon")
      return on(std::string(button) + "On");
  if (key.size() == 9 && key.substr(0, 4) == "deco" && key.substr(5) == "Icon")
    return on(std::string("deco") + key[4] + "On");
  if (key == "tabsGroupLeft" || key == "tabsGroupRight")
    return on("tabsGroup");
  if (key.substr(0, 4) == "tabs" && ends_with(key, "Icon"))
    return on("tabsIconsOn");
  if (key.substr(0, 10) == "footerIcon")
    return on("footer");
  return true;
}

/* The pack's name for an import: ?name=, zhitheme.json name, themeName, the
   uploaded file's name, "Imported"; made valid. */
inline std::string import_name(std::string_view query, std::string_view info_name,
                               std::string_view theme_name, std::string_view file_stem) {
  for (const std::string_view candidate : {query, info_name, theme_name, file_stem}) {
    const std::string name = safe_theme_name(candidate);
    if (!name.empty())
      return name;
  }
  return "Imported";
}

/* ---- pack files (themes_pack.cpp: no server code, host-tested) -------------------- */

struct Unpacked {
  std::string theme_text;   /* theme.ztheme */
  std::string info_name;    /* zhitheme.json "name" */
  struct Asset {
    const Kind *kind;
    std::string file, original; /* the safe name in @staging/<kind>/, the pack's name */
  };
  std::vector<Asset> assets;
  int skipped = 0;          /* entries not taken (other names, kinds, caps, doubles) */
  std::string error;        /* why the pack is refused, plain English */
};

/* Checks every entry of zip @zip_path first (5.2 rules), then writes the
   accepted assets into @staging/<kind>/<safe name> (made here, files made
   new, never more than an entry declares). False + out->error when the pack
   is refused; the caller removes @staging either way on failure. */
bool unpack(const std::string &zip_path, const std::string &staging, Unpacked *out);

struct Packed {
  int files = 0, missing = 0;
  std::string error;
};

/* Writes the pack of @theme (read from @root) to @zip_path: theme.ztheme
   (Serialize(pack)), zhitheme.json, and the files its switched-on File
   fields name, stored. */
bool write_pack(const AkThemes::Theme &theme, const std::string &root,
                const std::string &data_root, const std::string &zip_path, Packed *out);

/* Removes @path and everything below it, never following links. */
void remove_tree(const std::string &path);

/* A theme value as a file writes it, from a number: shortest form that
   reads back the same, no exponent, at most 6 decimals ("1", "0.5", "-12"). */
inline std::string num_raw(double v) {
  if (!(v == v) || v > 1e15 || v < -1e15)
    return "0";
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.6f", v);
  std::string s = buf;
  while (!s.empty() && s.back() == '0')
    s.pop_back();
  if (!s.empty() && s.back() == '.')
    s.pop_back();
  if (s == "-0" || s.empty())
    s = "0";
  return s;
}

/* Themes r2 (D32): a PUT number inside the field's range (a rounding
   crumb past an end is let through; Theme::Set clamps it). */
inline bool in_range(const AkThemes::Field &field, double v) {
  return v == v && v >= field.min - 1e-6 && v <= field.max + 1e-6;
}

/* A raw value of a field ("150", "true", "'#ffffff'") as its JSON type. */
inline bool unquote(std::string_view raw, std::string *out) {
  if (raw.size() >= 2 && raw.front() == '\'' && raw.back() == '\'') {
    *out = std::string(raw.substr(1, raw.size() - 2));
    return true;
  }
  *out = std::string(raw);
  return false;
}

} // namespace web::themes

namespace web::api {
/* Shared by themes.cpp, themes_assets.cpp and themes_web.cpp. */
/* {name}: a valid theme name whose .ztheme exists; else answers 400/404. */
bool theme_param(Request &req, Response &res, std::string *name);
std::string theme_path(const std::string &name); /* <root>/<name>.ztheme */
std::string request_header(const Request &req, const char *name);
bool replace_wanted(const Request &req); /* X-Replace: 1 */
/* An open regular file, whole or the one byte range asked for (takes @fd). */
void serve_fd(Request &req, Response &res, int fd, const char *type, const char *cache);
/* "<root>/.tmp/util", made when missing; "" when it cannot be made. */
std::string temp_dir();
void register_themes_assets();
void register_themes_web();
} // namespace web::api
