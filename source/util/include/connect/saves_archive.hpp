#pragma once

/* Save game zips (/api/v1/saves, connect/api/saves.cpp): <TITLE>/sdimg_*
   (+ PS4 <slot>.bin) and aniketos-save.json at the top, stored (the images
   are sealed, they do not compress). miniz, files streamed, never whole in
   RAM. Host-tested in util/tests/test_remote_saves.cpp. */

#include "remote_saves.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace web::saves {

/* Bytes done so far of the current zip. */
using Progress = void (*)(uint64_t done, void *user);

/* @zip_path from @dir/<each of @names> as <title>/<name> plus @manifest,
   through @zip_path.part (removed on failure). */
bool write_zip(const std::string &zip_path, const std::string &dir, const std::string &title,
               const std::vector<std::string> &names, const std::string &manifest,
               Progress progress, void *user, std::string *error);

/* Opens and checks @zip_path for @title (remote_saves::plan_zip); *manifest
   gets aniketos-save.json ("" when the zip has none). */
bool check_zip(const std::string &zip_path, const std::string &title, bool ps4_target,
               remote_saves::Plan *plan, std::string *manifest, std::string *error);

/* check_zip again, then every planned file into the existing folder
   @dest_dir under its own name (CRC checked by miniz); a failed file is
   removed, the ones before it stay for the caller to clean up. */
bool extract_zip(const std::string &zip_path, const std::string &title, bool ps4_target,
                 const std::string &dest_dir, Progress progress, void *user,
                 std::vector<std::string> *names, std::string *error);

} // namespace web::saves
