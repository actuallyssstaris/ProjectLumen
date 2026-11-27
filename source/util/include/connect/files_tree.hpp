/* Remote control API, file manager (api/files.cpp): the filesystem walks of
   a copy / move / delete job and the safe opens they need. Full paths only
   (no *at calls, see files_rules.hpp): every step first re-checks its folder
   with files_rules::same_folder (realpath + lstat dev/inode), so a folder
   renamed or swapped for a symlink while a job runs is refused, never
   followed, and a pulled drive fails instead of writing onto the empty
   mount folder. POSIX only: host-tested in util/tests/test_remote_files.cpp. */
#pragma once

#include "connect/files_rules.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>

namespace web::files_tree {

using files_rules::Err;

/* Regular file @real for reading. lstat first, so a FIFO, device node or
   link is refused before open() (no driver side effect, no blocked read). */
Err open_file(const std::string &real, int *fd, struct stat *st);
/* Folder @real as checked now: a real folder (not a link) that resolves to
   itself on @dev, else ReadOnly (a pulled drive leaves an empty folder on
   the system disk under the same path). *st = its lstat, for same_folder. */
Err check_dir(const std::string &real, dev_t dev, struct stat *st);
/* A new temp file "<name>.ak-part" in folder @dir (O_EXCL; a taken name moves
   on to "<name>.1.ak-part"...); never removes anything already there.
   *part = its full path, *st = its fstat (for files_rules::drop). */
Err open_part(const std::string &dir, const std::string &name, std::string *part, int *fd,
              struct stat *st, const struct stat *was = nullptr);
/* NoSpace unless @need bytes fit in folder @dir with @margin left free. */
Err room(const std::string &dir, uint64_t need, uint64_t margin);
/* Folder @dir_real is @src_real or inside it, by (dev, inode) of each folder
   up its path: catches aliases a string check misses (case-insensitive exFAT). */
bool holds(const std::string &src_real, const std::string &dir_real);

/* One item's walk. */
struct Walk {
  const std::atomic<bool> *cancel = nullptr;
  std::function<void(uint64_t)> progress;           /* bytes copied / entries removed */
  std::function<void(const std::string &)> current; /* name being copied */
  dev_t dev = 0;                /* the source's filesystem: never left */
  uint64_t margin = 0;          /* bytes the target keeps free */
  uint64_t entries_left = UINT64_MAX; /* copy budget: a self-feeding copy stops */
  bool count_removed = false;   /* remove_tree reports progress */
  size_t skipped = 0;           /* links, devices, foreign mounts, our own copies */
  std::set<std::pair<dev_t, ino_t>> made; /* folders this job made */
  std::vector<uint8_t> buf;
};

/* Bytes of regular files and entries under @path on @dev (stops at @max
   entries, or when @cancel turns true). */
void measure(const std::string &path, dev_t dev, uint64_t *bytes, uint64_t *entries,
             uint64_t max, const std::atomic<bool> *cancel = nullptr,
             bool skip_parts = false);
/* @src into folder @dst_dir (lstat @dst_st) as @name, never over anything.
   Links, devices, other filesystems and folders this job made are skipped
   (counted), never followed. */
Err copy_tree(Walk &w, const std::string &src, const std::string &dst_dir,
              const struct stat &dst_st, const std::string &name, bool rename, std::string *made);
/* Deletes @dir/@name (a link itself, never its target) while @dir is still
   the folder @dir_st described; refuses to enter another filesystem mounted
   below. */
Err remove_tree(Walk &w, const std::string &dir, const struct stat &dir_st,
                const std::string &name);

} // namespace web::files_tree
