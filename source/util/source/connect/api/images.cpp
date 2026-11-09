/* /api/v1/images: the game images ShadowMountPlus mounts (.ffpkg UFS,
   .exfat, .ffpfs), found where it looks (its config.ini scan paths and depth,
   else its defaults; research note R7). Uploads land in its internal scan
   folder under a hidden name and are renamed when complete; its own folder
   watcher then mounts them, so there is no rescan call. Ids, never paths. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/package_rules.hpp"

#include "remote_apps.hpp"

#include <onion/proc_query.h>

#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <set>
#include <string>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

namespace rules = web::package_rules;

constexpr const char *kSmpConfig = "/data/shadowmount/config.ini";
constexpr size_t kMaxConfig = 64 * 1024;
constexpr size_t kMaxListed = 500;
constexpr size_t kMaxParam = 256 * 1024;

/* A small file's text, "" when missing or over @limit. */
std::string read_small(const std::string &path, size_t limit) {
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return {};
  std::string text;
  char buf[4096];
  ssize_t n = 0;
  while ((n = read(fd, buf, sizeof(buf))) > 0 && text.size() <= limit)
    text.append(buf, static_cast<size_t>(n));
  close(fd);
  return text.size() <= limit ? text : std::string();
}

rules::SmpConfig config() { return rules::smp_config(read_small(kSmpConfig, kMaxConfig)); }

struct Image {
  std::string path;
  uint64_t size = 0;
};

/* ShadowMountPlus' walk (sm_scan_tree.c): images in every folder it reads,
   @remaining folders deep; hidden names and a root's "backports" skipped.
   shortcut: it also stops at game folders (sce_sys) and other scan roots;
   images there are listed though it would not mount them. */
void walk(const std::string &folder, unsigned remaining, bool root,
          std::set<std::string> &seen, std::vector<Image> &out) {
  if (remaining == 0)
    return;
  DIR *dir = opendir(folder.c_str());
  if (!dir)
    return;
  std::vector<std::string> folders;
  while (const dirent *entry = readdir(dir)) {
    if (entry->d_name[0] == '.' || out.size() >= kMaxListed ||
        (root && std::strcmp(entry->d_name, "backports") == 0))
      continue;
    const std::string path = folder + "/" + entry->d_name;
    struct stat st {};
    if (stat(path.c_str(), &st) != 0)
      continue;
    if (S_ISREG(st.st_mode) && *rules::image_type(entry->d_name)) {
      if (seen.insert(path).second)
        out.push_back({path, static_cast<uint64_t>(st.st_size)});
    } else if (S_ISDIR(st.st_mode)) {
      folders.push_back(path);
    }
  }
  closedir(dir);
  for (const std::string &path : folders)
    walk(path, remaining - 1, false, seen, out);
}

std::vector<Image> scan(const rules::SmpConfig &cfg) {
  std::set<std::string> seen;
  std::vector<Image> found;
  for (const std::string &root : cfg.roots)
    walk(root, cfg.depth, true, seen, found);
  return found;
}

bool mounted(const std::string &mount_point) {
  struct statfs st {};
  return statfs(mount_point.c_str(), &st) == 0 &&
         std::strcmp(st.f_mntonname, mount_point.c_str()) == 0;
}

cJSON *item_json(const Image &image) {
  const std::string name = image.path.substr(image.path.find_last_of('/') + 1);
  const std::string id = rules::file_id(image.path);
  const std::string where = rules::location(image.path);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "id", id.c_str());
  cJSON_AddStringToObject(o, "name", name.c_str());
  cJSON_AddStringToObject(o, "type", rules::image_type(name));
  cJSON_AddStringToObject(o, "location", where.c_str());
  cJSON_AddStringToObject(o, "folder",
                          image.path.substr(0, image.path.find_last_of('/')).c_str());
  cJSON_AddNumberToObject(o, "size", static_cast<double>(image.size));
  const std::string mount_point = rules::smp_mount_point(image.path);
  const bool up = mounted(mount_point);
  cJSON_AddBoolToObject(o, "mounted", up);
  if (!up)
    return o;
  cJSON_AddStringToObject(o, "mount_path", mount_point.c_str());
  /* the game inside: its param.json at the image root */
  if (Json param = json(remote_apps::param_json(
          read_small(mount_point + "/sce_sys/param.json", kMaxParam)))) {
    const std::string title_id = onion_cjson::string_item(param.get(), "titleId", "");
    const remote_apps::Meta meta = remote_apps::meta_from_param(title_id, param.get());
    cJSON_AddStringToObject(o, "title", meta.title.c_str());
    cJSON_AddStringToObject(o, "title_id", title_id.c_str());
    cJSON_AddStringToObject(o, "version", meta.version.c_str());
  }
  return o;
}

bool find_image(Response &res, const std::string &id, Image *out) {
  if (!rules::valid_file_id(id)) {
    fail(res, 400, "invalid_id", "Not an image id.");
    return false;
  }
  for (const Image &image : scan(config()))
    if (rules::file_id(image.path) == id) {
      *out = image;
      return true;
    }
  fail(res, 404, "not_found", "No such image; reload the list.");
  return false;
}

void list_images(Request &, Response &res) {
  const rules::SmpConfig cfg = config();
  cJSON *items = cJSON_CreateArray();
  for (const Image &image : scan(cfg))
    cJSON_AddItemToArray(items, item_json(image));
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "items", items);
  cJSON_AddBoolToObject(data, "shadowmount_running", onion_find_pid_substr("shadowmount") > 0);
  cJSON_AddNumberToObject(data, "scan_depth", cfg.depth);
  const std::string folder = rules::smp_upload_root(cfg);
  cJSON_AddStringToObject(data, "upload_folder", folder.c_str());
  ok(res, data);
}

void upload(Request &req, Response &res) {
  const auto it = req.headers.find("x-filename");
  const std::string name =
      rules::image_name(it == req.headers.end() ? std::string() : it->second);
  if (name.empty()) {
    fail(res, 400, "invalid_name", "X-Filename must be a .ffpkg, .exfat or .ffpfs file name.");
    return;
  }
  const rules::SmpConfig cfg = config();
  const std::string folder = rules::smp_upload_root(cfg);
  if (!make_folders(folder)) {
    fail(res, 500, "io", "The images folder could not be made.");
    return;
  }
  bool replaced = false;
  /* shortcut: no header check (a UFS superblock sits at 64 KiB); a wrong
     file just fails to mount in ShadowMountPlus. */
  if (!receive_large_file(req, res, folder, name, nullptr, &replaced))
    return;
  changed("images");
  const std::string path = folder + "/" + name;
  struct stat st {};
  (void)stat(path.c_str(), &st);
  cJSON *data = item_json({path, static_cast<uint64_t>(st.st_size)});
  cJSON_AddBoolToObject(data, "replaced", replaced);
  bool scanned = false;
  for (const std::string &root : cfg.roots)
    scanned = scanned || root == folder;
  cJSON_AddBoolToObject(data, "scanned", scanned);
  ok(res, data, 201);
}

void delete_image(Request &req, Response &res) {
  Image image;
  if (!find_image(res, req.params["id"], &image))
    return;
  const auto force = req.query.find("force");
  if (mounted(rules::smp_mount_point(image.path)) &&
      (force == req.query.end() || force->second != "1")) {
    fail(res, 409, "mounted",
         "ShadowMountPlus has this image mounted; close its game and send ?force=1.");
    return;
  }
  if (unlink(image.path.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be deleted.");
    return;
  }
  changed("images"); /* ShadowMountPlus unmounts it on its next scan */
  ok(res, nullptr);
}

} // namespace

void register_images() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/images", Authed, list_images);
  route(Method::Post, "/api/v1/images/upload", kDanger | Streamed | Large, upload);
  route(Method::Delete, "/api/v1/images/{id}", kDanger, delete_image);
}

} // namespace web::api
