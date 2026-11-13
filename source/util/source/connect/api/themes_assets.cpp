/* /api/v1/themes/{name}/assets: a theme's wallpapers, icons and fonts
   (<root>/<name>/<kind>/), listed, served with Range (iOS Safari needs it
   for <video>), uploaded through receive_large_file and deleted; the
   personal avatars folder (ShellUI/avatars) listed and served, read only. */
#include "api_common.hpp"
#include "connect/media_rules.hpp"
#include "themes_internal.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace web::api {
namespace {

namespace th = web::themes;
constexpr size_t kMaxListed = 500;

std::string folder_of(const std::string &theme, const th::Kind &kind) {
  return kind.asset == AkThemes::Asset::Avatars
             ? std::string(th::kAvatarDir)
             : AkThemes::Store::AssetDir(th::kRoot, theme, kind.asset);
}

cJSON *list_folder(const std::string &dir) {
  cJSON *items = cJSON_CreateArray();
  DIR *d = dir.empty() ? nullptr : opendir(dir.c_str());
  if (!d)
    return items;
  size_t n = 0;
  while (const dirent *e = readdir(d)) {
    if (n >= kMaxListed)
      break;
    if (!AkThemes::ValidAssetName(e->d_name) || !*th::asset_type(e->d_name))
      continue; /* hidden files, upload parts, other types */
    struct stat st {};
    if (lstat((dir + "/" + e->d_name).c_str(), &st) != 0 || !S_ISREG(st.st_mode))
      continue;
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "name", e->d_name);
    cJSON_AddNumberToObject(item, "bytes", static_cast<double>(st.st_size));
    cJSON_AddNumberToObject(item, "modified", static_cast<double>(st.st_mtime));
    cJSON_AddItemToArray(items, item);
    ++n;
  }
  closedir(d);
  return items;
}

void list_assets(Request &req, Response &res) {
  std::string name;
  if (!theme_param(req, res, &name))
    return;
  cJSON *data = cJSON_CreateObject();
  for (const th::Kind &kind : th::kKinds)
    cJSON_AddItemToObject(data, kind.name, list_folder(folder_of(name, kind)));
  ok(res, data);
}

/* {kind}/{file} of the route: the kind, the file name (ValidAssetName). */
bool asset_params(Request &req, Response &res, const th::Kind **kind, std::string *file) {
  std::string kind_name;
  if (!text_param(req, res, "kind", &kind_name, 16) || !text_param(req, res, "file", file, 128))
    return false;
  *kind = th::find_kind(kind_name);
  if (!*kind) {
    fail(res, 404, "not_found", "Kinds are wallpapers, icons, fonts and avatars.");
    return false;
  }
  if (!AkThemes::ValidAssetName(*file)) {
    fail(res, 400, "invalid_name", "File names use letters, digits, '.', '-' and '_' (under 80).");
    return false;
  }
  return true;
}

void get_asset(Request &req, Response &res) {
  std::string name, file;
  const th::Kind *kind = nullptr;
  if (!theme_param(req, res, &name) || !asset_params(req, res, &kind, &file))
    return;
  const char *type = th::asset_type(file);
  if (!*type) {
    fail(res, 415, "bad_type", "This kind of file is not served.");
    return;
  }
  const std::string dir = folder_of(name, *kind);
  const int fd = dir.empty() ? -1 : open((dir + "/" + file).c_str(), O_RDONLY | O_NOFOLLOW);
  serve_fd(req, res, fd, type, "private, max-age=3600");
}

void put_asset(Request &req, Response &res) {
  std::string name, file;
  const th::Kind *kind = nullptr;
  if (!theme_param(req, res, &name) || !asset_params(req, res, &kind, &file))
    return;
  if (!kind->writable) {
    fail(res, 405, "read_only", "Avatars are added in the Shell Menu's avatar page, not in a theme.");
    return;
  }
  const std::string ext = th::extension(file);
  const uint64_t cap = th::asset_cap(*kind, ext);
  if (!cap) {
    fail(res, 415, "bad_type", "Wallpapers take .mp4, .png and .jpg; icons .png; fonts .ttf and .otf.");
    return;
  }
  if (static_cast<uint64_t>(req.content_length) > cap) {
    fail(res, 413, "too_large", "The file is larger than this kind takes.");
    return;
  }
  const std::string dir = folder_of(name, *kind);
  if (dir.empty() || !make_folders(dir)) {
    fail(res, 500, "io", "The theme's folder could not be made.");
    return;
  }
  bool replaced = false;
  if (!receive_large_file(req, res, dir, file, media_rules::head_check(ext), &replaced,
                          "The file's contents do not match its type."))
    return;
  changed("themes");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "kind", kind->name);
  cJSON_AddStringToObject(data, "name", file.c_str());
  cJSON_AddNumberToObject(data, "bytes", static_cast<double>(req.content_length));
  cJSON_AddBoolToObject(data, "replaced", replaced);
  ok(res, data, 201);
}

void delete_asset(Request &req, Response &res) {
  std::string name, file;
  const th::Kind *kind = nullptr;
  if (!theme_param(req, res, &name) || !asset_params(req, res, &kind, &file))
    return;
  if (!kind->writable) {
    fail(res, 405, "read_only", "Avatars are not deleted here.");
    return;
  }
  const std::string path = folder_of(name, *kind) + "/" + file;
  struct stat st {};
  if (lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    fail(res, 404, "not_found", "There is no such file.");
    return;
  }
  if (unlink(path.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be deleted.");
    return;
  }
  changed("themes");
  ok(res, nullptr);
}

} // namespace

void register_themes_assets() {
  constexpr unsigned kWrite = Authed | Mutating;
  route(Method::Get, "/api/v1/themes/{name}/assets", Authed, list_assets);
  route(Method::Get, "/api/v1/themes/{name}/assets/{kind}/{file}", Authed, get_asset);
  route(Method::Put, "/api/v1/themes/{name}/assets/{kind}/{file}", kWrite | Streamed | Large, put_asset);
  route(Method::Delete, "/api/v1/themes/{name}/assets/{kind}/{file}", kWrite, delete_asset);
}

} // namespace web::api
