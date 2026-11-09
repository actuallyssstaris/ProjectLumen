/* Remote op "packages.install" {path}: installs a .pkg exactly as the
 * Aniketos button's "Install packages" does (PackageFiles::Start: the system
 * installer, progress in Downloads, the same TV notice). UI thread, like the
 * menu. @path is as ShellUI sees the file (util maps /data and /mnt/usbN). */
#include "remote_internal.hpp"

#include "aniketos_shell/home/package_files.hpp"
#include "onion_cjson.hpp"
#include "pkg_meta.hpp"

#include <string>

namespace RemoteBridge::detail {
namespace {

bool install_op(const std::string &args_json, std::string &result,
                std::string &error_code) {
  onion_cjson::Root args(args_json);
  const cJSON *path = cJSON_GetObjectItemCaseSensitive(args.get(), "path");
  if (!cJSON_IsString(path) || !pkg_meta::install_path_allowed(path->valuestring)) {
    error_code = "bad_request";
    return false;
  }
  const int code = PackageFiles::Start(path->valuestring);
  cJSON *out = cJSON_CreateObject();
  cJSON_AddNumberToObject(out, "result", code);
  result = onion_cjson::print_owned(out);
  return true;
}

} // namespace

void packages_register() { remote_register("packages.install", install_op, true); }

} // namespace RemoteBridge::detail
