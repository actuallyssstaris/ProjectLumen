/* Themes r2 in Connect: the pure rules of the layout, covers, avatars and
   SteamGridDB grids routes (themes contract r2, section 5), kept apart from
   the server so the host tests can check them (test_themes_layout.cpp).
   The SteamGridDB sizes per picture format follow ZhiThemes' editor (CT_FMT,
   theme/editor.html) - ZhiThemes by Zhi - modified for AniketosHEN. */
#pragma once

#include "aniketos_themes/layout.hpp"
#include "aniketos_themes/ztheme.hpp"
#include "connect/media_rules.hpp"
#include "themes_internal.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace web::themes {

constexpr const char *kCoversDir = ONION_DIST_DATA_ROOT "/covers";
constexpr const char *kFolderIconsDir = ONION_DIST_DATA_ROOT "/covers/folders";

/* ---- If-Match of PUT /themes/layout ------------------------------------------- */

/* @etag is the file's current ETag ("" = no file yet). With a file the header
   must name exactly its ETag; without one it must be absent or "*". */
inline bool if_match_ok(std::string_view header, std::string_view etag) {
  if (etag.empty())
    return header.empty() || header == "*";
  return header == etag;
}

/* ---- covers library ----------------------------------------------------------- */

/* The largest upload a covers name takes (0 = refused): pictures 16 MiB,
   videos 256 MiB, folder icons 4 MiB. */
inline uint64_t cover_cap(std::string_view name, bool folder_icon) {
  if (folder_icon)
    return AkThemes::Layout::ValidFolderIconName(name) ? 4 * kMiB : 0;
  if (!AkThemes::Layout::ValidCoverName(name))
    return 0;
  return extension(name) == ".mp4" ? 256 * kMiB : 16 * kMiB;
}

/* A personal avatar name: a plain asset name ending .png .jpg .jpeg or .gif. */
inline bool avatar_name_ok(std::string_view name) {
  const std::string ext = extension(name);
  return AkThemes::ValidAssetName(name) &&
         (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".gif");
}
constexpr uint64_t kMaxAvatar = 8 * kMiB;

/* "<TITLE>_<fmt>_" of a cover name, for the next free number. */
inline std::string cover_prefix(std::string_view title, std::string_view fmt) {
  return std::string(title) + "_" + std::string(fmt) + "_";
}

/* The next picture number of @title/@fmt in @files (highest + 1, Zhi's
   kNext); 0 when 999 is taken. */
inline int next_cover_n(const std::vector<std::string> &files, std::string_view title,
                        std::string_view fmt) {
  const std::string prefix = cover_prefix(title, fmt);
  int max = 0;
  for (const std::string &f : files) {
    if (f.compare(0, prefix.size(), prefix) != 0 || !AkThemes::Layout::ValidCoverName(f))
      continue;
    max = std::max(max, std::atoi(f.c_str() + prefix.size()));
  }
  return max >= 999 ? 0 : max + 1;
}

/* What a covers fetch of @url for @fmt saves: ".png"/".jpg" (SteamGridDB
   picture), ".mp4" (motionbgs video, 16x9 only); "convert" for an animated
   or WebP picture (the browser converts it); "" when not allowed. The real
   type is checked again on the bytes (fetched_ext). */
inline std::string cover_fetch_ext(std::string_view url, std::string_view fmt) {
  const Site site = site_of(url);
  const std::string path = lower(url_path(url));
  if (path.find("..") != std::string::npos)
    return {};
  if (site == Site::SgdbCdn) {
    if (ends_with(path, ".webp") || ends_with(path, ".gif"))
      return "convert";
    if (!fetch_source_ok(url))
      return {};
    return ends_with(path, ".png") ? ".png" : ".jpg";
  }
  if (site == Site::Motionbgs && fmt == "16x9" && fetch_source_ok(url))
    return ".mp4";
  return {};
}

/* The extension the downloaded bytes really are: ".png", ".jpg", ".mp4"
   (only when @video), "convert" for WebP/GIF, "" for anything else. */
inline std::string fetched_ext(const uint8_t *head, size_t n, bool video) {
  if (media_rules::png_head(head, n))
    return ".png";
  if (media_rules::jpeg_head(head, n))
    return ".jpg";
  if (video && media_rules::mp4_head(head, n))
    return ".mp4";
  if (media_rules::webp_head(head, n) || media_rules::gif_head(head, n))
    return "convert";
  return {};
}

/* ---- SteamGridDB grids per picture format ----------------------------------- */

/* The API address for @fmt (1x1 2x3 92x43 16x9 logo) of game @id, "" when
   @fmt is unknown. @anim: animated pictures (WebP/GIF/APNG, converted in the
   browser) instead of still PNG/JPEG. */
inline std::string sgdb_grid_url(std::string_view id, std::string_view fmt,
                                 std::string_view page, bool anim) {
  std::string url = "https://www.steamgriddb.com/api/v2/";
  if (fmt == "1x1")
    url += "grids/game/" + std::string(id) + "?dimensions=512x512,1024x1024";
  else if (fmt == "2x3")
    url += "grids/game/" + std::string(id) + "?dimensions=600x900,342x482,660x930";
  else if (fmt == "92x43")
    url += "grids/game/" + std::string(id) + "?dimensions=460x215,920x430";
  else if (fmt == "16x9")
    url += "heroes/game/" + std::string(id) + "?nsfw=false";
  else if (fmt == "logo")
    url += "logos/game/" + std::string(id) + "?nsfw=false";
  else
    return {};
  if (fmt != "16x9" && fmt != "logo")
    url += "&nsfw=false";
  url += "&humor=any";
  if (anim)
    url += "&types=animated";
  else
    url += fmt == "logo" ? "&types=static&mimes=image/png" : "&types=static&mimes=image/png,image/jpeg";
  if (!page.empty())
    url += "&page=" + std::string(page);
  return url;
}

} // namespace web::themes

namespace web::api {
/* themes_layout.cpp / themes_covers.cpp, registered from register_themes_web() */
void register_themes_layout();
void register_themes_covers();
/* Removes what an earlier run left in <themes>/.tmp/util (util start only). */
void clean_util_temp();
} // namespace web::api
