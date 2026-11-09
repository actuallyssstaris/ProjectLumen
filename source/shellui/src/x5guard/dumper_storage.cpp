/* x5Guard System UI Dumper: the size of the dump folder and emptying it, for the
   Toolbox page (see x5guard/dumper.hpp). */
#include "x5guard/dumper.hpp"

#include <onion/distribution.h>
#include <onion/fs.h>
#include <onion/log.h>

#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <string>
#include <sys/stat.h>

namespace X5Guard::Dumper {
namespace {

/* the sandbox view of Folder(), where ShellUI writes (as dumper.cpp) */
constexpr const char *kRoot = ONION_DIST_USER_DATA_ROOT "/dumps/rnps";
/* <root>/<firmware>/<file>: deeper or more is not ours, and the page that
   asks must open quickly */
constexpr int kMaxDepth = 3;
constexpr int kMaxEntries = 4096;

/* Adds the files under dir; false when dir cannot be opened. */
bool walk(const std::string &dir, int depth, unsigned long long *bytes,
          int *files, int *entries) {
  DIR *d = opendir(dir.c_str());
  if (!d)
    return false;
  while (const struct dirent *e = readdir(d)) {
    if (!std::strcmp(e->d_name, ".") || !std::strcmp(e->d_name, ".."))
      continue;
    if (++*entries > kMaxEntries)
      break;
    const std::string path = dir + "/" + e->d_name;
    struct stat st {};
    if (lstat(path.c_str(), &st) != 0)
      continue;
    if (S_ISDIR(st.st_mode)) {
      if (depth < kMaxDepth)
        (void)walk(path, depth + 1, bytes, files, entries);
    } else if (S_ISREG(st.st_mode)) {
      *bytes += static_cast<unsigned long long>(st.st_size);
      ++*files;
    }
  }
  closedir(d);
  return true;
}

} // namespace

bool FolderUsage(unsigned long long *bytes, int *files) {
  *bytes = 0;
  *files = 0;
  int entries = 0;
  if (!walk(kRoot, 1, bytes, files, &entries)) {
    const int err = errno;
    if (err == ENOENT)
      return true; /* nothing saved yet */
    LOG_WARN("[X5GUARD:DUMP] %s cannot be read (errno %d)", kRoot, err);
    return false;
  }
  if (entries > kMaxEntries)
    LOG_WARN("[X5GUARD:DUMP] %s: counted the first %d entries only", kRoot,
             kMaxEntries);
  return true;
}

bool DeleteAll() {
  if (if_exists(kRoot))
    (void)rmtree(kRoot); /* logs each entry it could not remove */
  const bool ok = !if_exists(kRoot);
  if (ok)
    ForgetSaved(); /* the next decrypt of each app writes it again */
  LOG_INFO("[X5GUARD:DUMP] delete %s: %s", kRoot, ok ? "done" : "failed");
  return ok;
}

} // namespace X5Guard::Dumper
