/* Themes r2: /api/v1/themes/covers (the personal picture library
   /data/AniketosHEN/covers with ZhiThemes' file names, and its folders/
   folder icons) and /api/v1/themes/avatars (pictures the editor's avatar
   maker makes, into ShellUI/avatars). Listed, served with Range, uploaded
   through receive_large_file with the name rule, a size cap and a check of
   the first bytes, deleted. Themes contract r2, 3.1 and 5. ZhiThemes by Zhi -
   modified for AniketosHEN: the file names are his (Assets/customtile,
   custombg), the routes ours. */
#include "api_common.hpp"
#include "connect/media_rules.hpp"
#include "themes_internal.hpp"
#include "themes_r2_rules.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace web::api {
namespace {

namespace th = web::themes;
namespace layout = AkThemes::Layout;

constexpr size_t kMaxListed = 4096;

cJSON *list_files(const std::string &dir, bool folder_icons) {
  cJSON *items = cJSON_CreateArray();
  DIR *d = opendir(dir.c_str());
  if (!d)
    return items;
  size_t n = 0;
  while (const dirent *e = readdir(d)) {
    if (n >= kMaxListed)
      break;
    if (!(folder_icons ? layout::ValidFolderIconName(e->d_name) : layout::ValidCoverName(e->d_name)))
      continue; /* upload parts, other files */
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

void list_covers(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "files", list_files(th::kCoversDir, false));
  cJSON_AddItemToObject(data, "folders", list_files(th::kFolderIconsDir, true));
  res.headers.emplace_back("Cache-Control", "no-store");
  ok(res, data);
}

/* Where a route's {file} lives and whether its name is valid there. */
struct Place {
  const char *dir;
  bool folder_icon, avatar;
};
constexpr Place kCovers{th::kCoversDir, false, false};
constexpr Place kFolders{th::kFolderIconsDir, true, false};
constexpr Place kAvatars{th::kAvatarDir, false, true};

bool name_ok(const Place &p, const std::string &file) {
  if (p.avatar)
    return th::avatar_name_ok(file);
  return p.folder_icon ? layout::ValidFolderIconName(file) : layout::ValidCoverName(file);
}

bool file_param(Request &req, Response &res, const Place &p, std::string *file) {
  if (!text_param(req, res, "file", file, 128))
    return false;
  if (!name_ok(p, *file)) {
    fail(res, 400, "invalid_name",
         p.avatar ? "Avatar names end in .png, .jpg, .jpeg or .gif (letters, digits, '.', '-', '_')."
         : p.folder_icon ? "Folder icons are .png files named with letters, digits, '.', '-' and '_'."
                         : "Pictures are named TITLEID_format_n.png/.jpg/.mp4 (format 1x1, 2x3, 92x43, 16x9 or logo).");
    return false;
  }
  return true;
}

void get_file(Request &req, Response &res, const Place &p) {
  std::string file;
  if (!file_param(req, res, p, &file))
    return;
  const int fd = open((std::string(p.dir) + "/" + file).c_str(), O_RDONLY | O_NOFOLLOW);
  serve_fd(req, res, fd, th::asset_type(file), "private, max-age=3600");
  res.headers.emplace_back("X-Content-Type-Options", "nosniff");
}

void put_file(Request &req, Response &res, const Place &p) {
  std::string file;
  if (!file_param(req, res, p, &file))
    return;
  const uint64_t cap = p.avatar ? th::kMaxAvatar : th::cover_cap(file, p.folder_icon);
  if (static_cast<uint64_t>(req.content_length) > cap) {
    fail(res, 413, "too_large",
         p.avatar ? "Avatars are at most 8 MiB."
         : p.folder_icon ? "Folder icons are at most 4 MiB."
                         : "Pictures are at most 16 MiB, videos 256 MiB.");
    return;
  }
  if (!make_folders(p.dir)) {
    fail(res, 500, "io", "The folder could not be made.");
    return;
  }
  bool replaced = false;
  if (!receive_large_file(req, res, p.dir, file, media_rules::head_check(th::extension(file)),
                          &replaced, "The file's contents do not match its type."))
    return;
  changed("themes");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", file.c_str());
  cJSON_AddNumberToObject(data, "bytes", static_cast<double>(req.content_length));
  cJSON_AddBoolToObject(data, "replaced", replaced);
  ok(res, data, 201);
}

void delete_file(Request &req, Response &res, const Place &p) {
  std::string file;
  if (!file_param(req, res, p, &file))
    return;
  const std::string path = std::string(p.dir) + "/" + file;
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

void clean_util_temp() {
  /* util starts: nothing of ours can be writing there now */
  th::remove_tree(std::string(th::kRoot) + "/.tmp/util");
}

void register_themes_covers() {
  constexpr unsigned kWrite = Authed | Mutating;
  constexpr unsigned kUpload = kWrite | Streamed | Large;
  route(Method::Get, "/api/v1/themes/covers", Authed, list_covers);
  route(Method::Get, "/api/v1/themes/covers/{file}", Authed,
        [](Request &q, Response &r) { get_file(q, r, kCovers); });
  route(Method::Put, "/api/v1/themes/covers/{file}", kUpload,
        [](Request &q, Response &r) { put_file(q, r, kCovers); });
  route(Method::Delete, "/api/v1/themes/covers/{file}", kWrite,
        [](Request &q, Response &r) { delete_file(q, r, kCovers); });
  route(Method::Get, "/api/v1/themes/covers/folders/{file}", Authed,
        [](Request &q, Response &r) { get_file(q, r, kFolders); });
  route(Method::Put, "/api/v1/themes/covers/folders/{file}", kUpload,
        [](Request &q, Response &r) { put_file(q, r, kFolders); });
  route(Method::Delete, "/api/v1/themes/covers/folders/{file}", kWrite,
        [](Request &q, Response &r) { delete_file(q, r, kFolders); });
  route(Method::Put, "/api/v1/themes/avatars/{file}", kUpload,
        [](Request &q, Response &r) { put_file(q, r, kAvatars); });
  route(Method::Delete, "/api/v1/themes/avatars/{file}", kWrite,
        [](Request &q, Response &r) { delete_file(q, r, kAvatars); });
}

} // namespace web::api
