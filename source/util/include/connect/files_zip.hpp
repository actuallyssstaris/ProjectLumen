/* Remote control API, file manager (api/files.cpp): "Create zip" and
   "Unpack". miniz, streamed through the file descriptors (never a whole file
   in RAM), full paths only (see files_rules.hpp). A zip is written to a
   "<name>.ak-part" temp file and committed without replacing anything; an
   archive unpacks into a new folder it makes itself, every entry checked
   first (no absolute paths, no "..", no links, no duplicates) and every
   folder on the way re-checked before each write, so nothing lands outside
   it. A failed or cancelled job leaves nothing behind. Host-tested in
   util/tests/test_remote_files.cpp. */
#pragma once

#include "connect/files_tree.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace web::files_zip {

using files_rules::Err;

constexpr size_t kMaxEntries = 100000;

/* One central directory record, as the zip says. */
struct Item {
  std::string name;
  uint64_t size = 0;
  bool dir = false, link = false, encrypted = false, supported = true;
};

/* What an unpack makes: per item its safe relative path ("" = skipped). */
struct Plan {
  std::vector<std::string> paths;
  uint64_t bytes = 0;   /* sum of the files' sizes */
  size_t skipped = 0;   /* links */
  std::string error;    /* "" or why the archive is refused, in English */
};

/* A zip entry name as a relative path under the new folder: '\' read as
   '/', "dir/" trimmed; false when absolute, empty, or a part is "." / ".."
   / longer than 255 bytes / "*.ak-part". */
bool entry_path(std::string_view name, std::string *out);
/* Checks every item: entry_path, encrypted or unsupported methods, at most
   kMaxEntries, no name twice, no file where a folder must go. */
Plan plan(const std::vector<Item> &items);

/* Reads the central directory of regular file @real (no FIFO, device or
   link) and plans it. Err::BadPath + plan->error for a refused archive. */
Err plan_file(const std::string &real, Plan *plan);

/* Zips @srcs (real paths; each goes in under its own name, folders with
   everything below on their filesystem; links, devices and other
   filesystems skipped and counted, unfinished "*.ak-part" files left out) as @name in folder
   @dir (lstat @dir_st), never over anything (@rename: "name (2).zip").
   w.progress gets bytes read, w.current the file being added. More than
   kMaxEntries entries: Err::BadPath and *why = "too_many". */
Err zip_tree(files_tree::Walk &w, const std::vector<std::string> &srcs, const std::string &dir,
             const struct stat &dir_st, const std::string &name, bool rename, std::string *made,
             std::string *why);

/* Unpacks zip @real into a new folder @name (@rename: "name (2)") in @dir
   (lstat @dir_st), after checking it fits with w.margin free. w.progress
   gets bytes written. On any error or cancel the new folder is removed and
   *made cleared; *why gets "bad_zip" when the archive itself is refused. */
Err unzip_tree(files_tree::Walk &w, const std::string &real, const std::string &dir,
               const struct stat &dir_st, const std::string &name, bool rename, std::string *made,
               std::string *why);

} // namespace web::files_zip
