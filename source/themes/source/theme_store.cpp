/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* Themes: the theme folder under /data/AniketosHEN/themes. The layout of a
   theme (<Name>.ztheme beside <Name>/{wallpapers,icons,fonts}), the name
   rules follow ZhiThemes (zt_storage.cpp,
   zt_install.cpp); the atomic writes, the backup, the path confinement and
   the copy-only import are AniketosHEN's. */
#include "aniketos_themes/theme_store.hpp"
#include "ztheme_internal.hpp"
#include "aniketos_themes/layout.hpp" /* Themes r2: ImportZhiThemes -> Layout (r2-editor-api) */

#include <onion/fs.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace AkThemes::Store {
namespace {

constexpr const char *kKinds[] = {"wallpapers", "icons", "fonts"};
constexpr Asset kKindAssets[] = {Asset::Wallpapers, Asset::Icons, Asset::Fonts};

std::atomic<unsigned> temp_counter{0};

bool fail(std::string *error, const std::string &why) {
  if (error)
    *error = why;
  return false;
}

std::string theme_file(const std::string &root, const std::string &name) {
  return root + "/" + name + ".ztheme";
}

bool is_file(const std::string &path, struct stat *out = nullptr) {
  struct stat st;
  if (lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
    return false;
  if (out)
    *out = st;
  return true;
}

bool is_dir(const std::string &path) {
  struct stat st;
  return lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

/* The whole file, or false when it is missing, not a regular file or larger
   than `limit`. */
bool read_file(const std::string &path, size_t limit, std::string *out) {
  struct stat st;
  if (!is_file(path, &st) || size_t(st.st_size) > limit)
    return false;
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return false;
  out->assign(size_t(st.st_size), '\0');
  size_t got = 0;
  while (got < out->size()) {
    const ssize_t n = read(fd, &(*out)[got], out->size() - got);
    if (n <= 0)
      break;
    got += size_t(n);
  }
  close(fd);
  out->resize(got);
  return got == size_t(st.st_size);
}

/* Themes r2 (F6): each side writes its temp files in its own folder and
   cleans only that one at its start. ShellUI sees the data folder under
   /user (theme_store.hpp), util does not. */
std::string temp_folder(const std::string &root) {
  return root + (root.starts_with("/user/") ? "/.tmp/shellui" : "/.tmp/util");
}

std::string temp_path(const std::string &root, const char *what) {
  return temp_folder(root) + "/" + what + "." + std::to_string(getpid()) + "." +
         std::to_string(temp_counter.fetch_add(1)) + "." +
         std::to_string(long(time(nullptr)));
}

bool write_all(int fd, const char *data, size_t size) {
  while (size > 0) {
    const ssize_t n = write(fd, data, size);
    if (n <= 0)
      return false;
    data += n;
    size -= size_t(n);
  }
  return true;
}

/* Temp file in this side's temp folder, fsync, then rename over `path`. */
bool write_atomic(const std::string &root, const std::string &path,
                  const std::string &data, std::string *error, mode_t mode = 0644) {
  if (!mkdir_tree(temp_folder(root).c_str()))
    return fail(error, "cannot make the themes folder");
  const std::string temp = temp_path(root, "write");
  const int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, mode);
  if (fd < 0)
    return fail(error, std::string("cannot write a temp file: ") + strerror(errno));
  const bool ok = write_all(fd, data.data(), data.size()) && fsync(fd) == 0;
  close(fd);
  if (!ok || rename(temp.c_str(), path.c_str()) != 0) {
    unlink(temp.c_str());
    return fail(error, "cannot write " + path + " (disk full?)");
  }
  return true;
}

/* A copy through this side's temp folder; never over an existing file. */
bool copy_file(const std::string &root, const std::string &from,
               const std::string &to) {
  if (!is_file(from) || access(to.c_str(), F_OK) == 0)
    return false;
  if (!mkdir_tree(temp_folder(root).c_str()))
    return false;
  const std::string temp = temp_path(root, "copy");
  const int in = open(from.c_str(), O_RDONLY);
  if (in < 0)
    return false;
  const int out = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (out < 0) {
    close(in);
    return false;
  }
  static constexpr size_t kChunk = 256 * 1024;
  std::string buffer(kChunk, '\0');
  bool ok = true;
  for (;;) {
    const ssize_t n = read(in, buffer.data(), kChunk);
    if (n == 0)
      break;
    if (n < 0 || !write_all(out, buffer.data(), size_t(n))) {
      ok = false;
      break;
    }
  }
  ok = ok && fsync(out) == 0;
  close(in);
  close(out);
  /* a name taken meanwhile is left alone: link-free check right before */
  if (!ok || access(to.c_str(), F_OK) == 0 || rename(temp.c_str(), to.c_str()) != 0) {
    unlink(temp.c_str());
    return false;
  }
  return true;
}

std::vector<std::string> dir_names(const std::string &path) {
  std::vector<std::string> names;
  DIR *dir = opendir(path.c_str());
  if (!dir)
    return names;
  while (dirent *entry = readdir(dir))
    if (entry->d_name[0] != '.')
      names.emplace_back(entry->d_name);
  closedir(dir);
  std::sort(names.begin(), names.end());
  return names;
}

int count_files(const std::string &path) {
  int count = 0;
  for (const std::string &name : dir_names(path))
    count += is_file(path + "/" + name) ? 1 : 0;
  return count;
}

std::string parent_of(const std::string &path) {
  const size_t slash = path.rfind('/');
  return slash == std::string::npos || slash == 0 ? std::string("/")
                                                  : path.substr(0, slash);
}

bool make_theme_dirs(const std::string &root, const std::string &name) {
  bool ok = true;
  for (const char *kind : kKinds)
    ok = mkdir_tree((root + "/" + name + "/" + kind).c_str()) && ok;
  return ok;
}

/* `path` resolved (symlinks followed) lies inside `dir` resolved. */
bool inside(const std::string &path, const std::string &dir) {
  char real_path[PATH_MAX], real_dir[PATH_MAX];
  if (!realpath(path.c_str(), real_path) || !realpath(dir.c_str(), real_dir))
    return false;
  const size_t n = std::strlen(real_dir);
  return std::strncmp(real_path, real_dir, n) == 0 && real_path[n] == '/';
}

} // namespace

std::vector<Summary> List(const std::string &root) {
  std::vector<Summary> list;
  for (const std::string &file : dir_names(root)) {
    if (file.size() <= 7 || file.compare(file.size() - 7, 7, ".ztheme") != 0)
      continue;
    Summary summary;
    summary.name = file.substr(0, file.size() - 7);
    struct stat st;
    if (!ValidThemeName(summary.name) || !is_file(root + "/" + file, &st))
      continue;
    summary.bytes = st.st_size;
    summary.modified = st.st_mtime;
    std::string text;
    summary.readable = read_file(root + "/" + file, kMaxThemeFile, &text) &&
                       Parse(text, nullptr, nullptr, nullptr);
    summary.wallpapers = count_files(AssetDir(root, summary.name, Asset::Wallpapers));
    summary.icons = count_files(AssetDir(root, summary.name, Asset::Icons));
    summary.fonts = count_files(AssetDir(root, summary.name, Asset::Fonts));
    list.push_back(std::move(summary));
  }
  return list;
}

bool Read(const std::string &root, const std::string &name, Theme *out,
          ParseReport *report, std::string *error) {
  if (!ValidThemeName(name))
    return fail(error, "not a valid theme name");
  std::string text;
  const std::string path = theme_file(root, name);
  struct stat st;
  if (!is_file(path, &st))
    return fail(error, "no such theme");
  if (size_t(st.st_size) > kMaxThemeFile)
    return fail(error, "the file is larger than 2 MiB");
  if (!read_file(path, kMaxThemeFile, &text))
    return fail(error, "cannot read the theme file");
  Theme theme;
  theme.name = name;
  if (!Parse(text, &theme, report, error))
    return false;
  theme.name = name;
  if (out)
    *out = std::move(theme);
  return true;
}

bool Write(const std::string &root, const Theme &theme, std::string *error) {
  if (!ValidThemeName(theme.name))
    return fail(error, "not a valid theme name");
  if (!mkdir_tree(root.c_str()) || !make_theme_dirs(root, theme.name))
    return fail(error, "cannot make the theme's folders");
  const std::string path = theme_file(root, theme.name);
  std::string previous;
  if (read_file(path, kMaxThemeFile, &previous)) {
    std::string ignored;
    if (!mkdir_tree((root + "/.backup").c_str()) ||
        !write_atomic(root, root + "/.backup/" + theme.name + ".ztheme", previous,
                      &ignored))
      return fail(error, "cannot keep a backup of the previous version");
  }
  return write_atomic(root, path, Serialize(theme, false), error);
}

bool Create(const std::string &root, const std::string &name,
            const std::string &from, std::string *error) {
  if (!ValidThemeName(name))
    return fail(error, "not a valid theme name");
  if (access(theme_file(root, name).c_str(), F_OK) == 0 ||
      access((root + "/" + name).c_str(), F_OK) == 0)
    return fail(error, "exists");
  Theme theme;
  if (!from.empty()) {
    if (!Read(root, from, &theme, nullptr, error))
      return false;
    /* a copy takes the source's files along, so its file values still work */
    if (!make_theme_dirs(root, name))
      return fail(error, "cannot make the theme's folders");
    for (const Asset kind : kKindAssets) {
      const std::string source = AssetDir(root, from, kind);
      for (const std::string &file : dir_names(source)) {
        const std::string target = AssetDir(root, name, kind) + "/" + file;
        if (!ValidAssetName(file) || !is_file(source + "/" + file) ||
            access(target.c_str(), F_OK) == 0)
          continue;
        if (!copy_file(root, source + "/" + file, target))
          return fail(error, "cannot copy " + file + " (disk full?)");
      }
    }
  }
  theme.name = name;
  return Write(root, theme, error);
}

bool Rename(const std::string &root, const std::string &from,
            const std::string &to, std::string *error) {
  if (!ValidThemeName(from) || !ValidThemeName(to))
    return fail(error, "not a valid theme name");
  if (from == to)
    return true;
  if (access(theme_file(root, to).c_str(), F_OK) == 0 ||
      access((root + "/" + to).c_str(), F_OK) == 0)
    return fail(error, "exists");
  Theme theme;
  if (!Read(root, from, &theme, nullptr, error))
    return false;
  const bool active = ActiveName(root) == from;
  if (is_dir(root + "/" + from) &&
      rename((root + "/" + from).c_str(), (root + "/" + to).c_str()) != 0)
    return fail(error, "cannot rename the theme's folder");
  theme.name = to; /* themeName follows the file name */
  const std::string old_prefix = "/data/AniketosHEN/themes/" + from + "/";
  for (Entry &entry : theme.values) {
    const Field *field = FindField(entry.key);
    if (!field || field->type != Type::File)
      continue;
    const std::string text = Internal::Unquote(entry.raw);
    if (!text.starts_with(old_prefix))
      continue;
    entry.raw = Quote("/data/AniketosHEN/themes/" + to + "/" +
                      text.substr(old_prefix.size()));
  }
  if (!Write(root, theme, error)) {
    rename((root + "/" + to).c_str(), (root + "/" + from).c_str());
    return false;
  }
  unlink(theme_file(root, from).c_str());
  if (active)
    return SetActiveName(root, to, error);
  return true;
}

bool Remove(const std::string &root, const std::string &name, std::string *error) {
  if (!ValidThemeName(name))
    return fail(error, "not a valid theme name");
  if (ActiveName(root) == name)
    return fail(error, "active_theme");
  const std::string path = theme_file(root, name);
  if (!is_file(path))
    return fail(error, "no such theme");
  if (unlink(path.c_str()) != 0)
    return fail(error, "cannot delete the theme file");
  /* its files go with it; .backup/<name>.ztheme stays as the one way back */
  if (is_dir(root + "/" + name))
    rmtree((root + "/" + name).c_str());
  return true;
}

std::string ActiveName(const std::string &root) {
  std::string text;
  if (!read_file(root + "/active.txt", 256, &text))
    return {};
  const size_t end = text.find_last_not_of(" \t\r\n");
  const size_t start = text.find_first_not_of(" \t\r\n");
  if (end == std::string::npos)
    return {};
  text = text.substr(start, end - start + 1);
  return ValidThemeName(text) ? text : std::string();
}

bool SetActiveName(const std::string &root, const std::string &name,
                   std::string *error) {
  if (!ValidThemeName(name))
    return fail(error, "not a valid theme name");
  if (!is_file(theme_file(root, name)))
    return fail(error, "no such theme");
  return write_atomic(root, root + "/active.txt", name + "\n", error);
}

std::string AssetDir(const std::string &root, const std::string &name, Asset kind) {
  switch (kind) {
  case Asset::Wallpapers:
    return root + "/" + name + "/wallpapers";
  case Asset::Icons:
    return root + "/" + name + "/icons";
  case Asset::Fonts:
    return root + "/" + name + "/fonts";
  case Asset::Avatars:
    return parent_of(root) + "/ShellUI/avatars";
  default:
    return {};
  }
}

std::string ResolveFile(const std::string &root, const std::string &data_root,
                        const std::string &name, Asset kind, std::string_view value) {
  const std::string text = Internal::Unquote(value);
  if (text.empty() || !ValidThemeName(name) || kind == Asset::None)
    return {};
  /* Themes r2 (F1, contract r2 3.4): media files of the kind only */
  if (ValidAssetName(text)) {
    if (!Internal::MediaExtension(kind, text))
      return {}; /* a system icon name, or a file of another type */
    const std::string dir = kind == Asset::Avatars
                                ? data_root + "/ShellUI/avatars"
                                : AssetDir(root, name, kind);
    const std::string path = dir + "/" + text;
    return inside(path, dir) ? path : std::string(); /* missing or a link out: "" */
  }
  /* an absolute value is written in the /data view of the theme files, and
     only one of the kind's media folders is taken */
  static constexpr std::string_view kDataView = "/data/AniketosHEN/";
  const std::string folder = Internal::MediaFolder(kind, text);
  if (folder.empty())
    return {};
  if (folder.starts_with("themes/")) {
    const std::string_view rest = std::string_view(folder).substr(7);
    if (rest.substr(0, rest.find('/')) != name)
      return {};
  }
  const std::string dir = data_root + "/" + folder;
  const std::string path = data_root + "/" + text.substr(kDataView.size());
  return inside(path, dir) ? path : std::string();
}

ImportReport ImportZhiThemes(const std::string &root, const std::string &data_root,
                             const std::string &zhi_root) {
  ImportReport report;
  const std::string themes = zhi_root + "/Themes";
  if (!is_dir(zhi_root)) {
    report.notes.push_back("no ZhiThemes folder; nothing to import");
    return report;
  }
  mkdir_tree(root.c_str());
  for (const std::string &file : dir_names(themes)) {
    if (file.size() <= 7 || file.compare(file.size() - 7, 7, ".ztheme") != 0)
      continue;
    const std::string source_name = file.substr(0, file.size() - 7);
    if (!ValidThemeName(source_name)) {
      ++report.skipped;
      report.notes.push_back("skipped a theme with an unusable name");
      continue;
    }
    /* Themes r2 (F11c): a name a Connect route uses gets a suffix */
    std::string name = source_name;
    if (ReservedThemeName(name)) {
      name += "_zt";
      report.notes.push_back(source_name + ": imported as " + name +
                             " (the site uses that name)");
    }
    if (access(theme_file(root, name).c_str(), F_OK) == 0) {
      ++report.skipped;
      report.notes.push_back(name + ": a theme of that name is already here; kept ours");
      continue;
    }
    std::string text, error;
    Theme theme;
    struct stat st;
    if (is_file(themes + "/" + file, &st) && size_t(st.st_size) > kMaxThemeFile)
      error = "the file is larger than 2 MiB"; /* as Read says it */
    if (!error.empty() || !read_file(themes + "/" + file, kMaxThemeFile, &text) ||
        !Internal::ParseWith(text, &theme, nullptr, &error, "/data/ZhiThemes/")) {
      ++report.failed;
      report.notes.push_back(name + ": not imported (" +
                             (error.empty() ? std::string("cannot read it") : error) + ")");
      continue;
    }
    theme.name = name;
    if (!make_theme_dirs(root, name)) {
      ++report.failed;
      report.notes.push_back(name + ": cannot make its folders");
      continue;
    }
    /* its own files */
    for (size_t k = 0; k < std::size(kKinds); ++k) {
      const std::string source = themes + "/" + source_name + "/" + kKinds[k];
      for (const std::string &asset : dir_names(source)) {
        if (!ValidAssetName(asset) || !is_file(source + "/" + asset))
          continue;
        const std::string target = AssetDir(root, name, kKindAssets[k]) + "/" + asset;
        if (access(target.c_str(), F_OK) == 0)
          continue;
        if (copy_file(root, source + "/" + asset, target)) {
          ++report.files;
        } else {
          ++report.failed;
          report.notes.push_back(name + ": could not copy " + asset);
        }
      }
    }
    /* values naming files elsewhere in the ZhiThemes folder: copied in, made bare */
    for (Entry &entry : theme.values) {
      const Field *field = FindField(entry.key);
      if (!field || field->type != Type::File)
        continue;
      std::string value = Internal::Unquote(entry.raw);
      if (value.starts_with("/user/"))
        value = value.substr(5);
      if (!value.starts_with("/data/ZhiThemes/"))
        continue;
      const std::string source = zhi_root + value.substr(std::strlen("/data/ZhiThemes"));
      const std::string bare(Internal::BaseName(value));
      const std::string dir = field->asset == Asset::Avatars
                                  ? data_root + "/ShellUI/avatars"
                                  : AssetDir(root, name, field->asset);
      if (!ValidAssetName(bare) || !inside(source, zhi_root) || !mkdir_tree(dir.c_str())) {
        entry.raw = "''";
        report.notes.push_back(name + ": " + entry.key + " named a file it cannot use; left empty");
        continue;
      }
      std::string file_name = bare;
      std::string target = dir + "/" + file_name;
      for (int n = 2; access(target.c_str(), F_OK) == 0; ++n) {
        const size_t dot = bare.rfind('.');
        const std::string stem = dot == std::string::npos ? bare : bare.substr(0, dot);
        const std::string ext = dot == std::string::npos ? std::string() : bare.substr(dot);
        file_name = stem + "-" + std::to_string(n) + ext;
        target = dir + "/" + file_name;
      }
      if (!ValidAssetName(file_name)) {
        entry.raw = "''";
        report.notes.push_back(name + ": " + entry.key + " has no room for its file; left empty");
        continue;
      }
      if (copy_file(root, source, target)) {
        ++report.files;
        entry.raw = "'" + file_name + "'";
      } else {
        ++report.failed;
        entry.raw = "''";
        report.notes.push_back(name + ": could not copy the file of " + entry.key);
      }
    }
    if (!Write(root, theme, &error)) {
      ++report.failed;
      report.notes.push_back(name + ": not written (" + error + ")");
      continue;
    }
    ++report.themes;
  }
  /* the shared avatars, names not taken only */
  const std::string avatars_from = zhi_root + "/Assets/avatars";
  const std::string avatars_to = data_root + "/ShellUI/avatars";
  for (const std::string &avatar : dir_names(avatars_from)) {
    if (!ValidAssetName(avatar) || !is_file(avatars_from + "/" + avatar) ||
        !mkdir_tree(avatars_to.c_str()) ||
        access((avatars_to + "/" + avatar).c_str(), F_OK) == 0)
      continue;
    if (copy_file(root, avatars_from + "/" + avatar, avatars_to + "/" + avatar))
      ++report.files;
    else
      ++report.failed;
  }
  /* Themes r2 (r2-editor-api hunk): Zhi's folders and cover choices into our
     personal layout.json, his pictures into covers/ (copied, never moved or
     overwritten); only while we have no layout.json (contract r2 3.2). */
  if (access((root + "/layout.json").c_str(), F_OK) != 0) {
    std::string active, text;
    if (read_file(zhi_root + "/active_theme.txt", 256, &active)) {
      const size_t end = active.find_last_not_of(" \t\r\n");
      active = end == std::string::npos ? std::string() : active.substr(0, end + 1);
    }
    std::vector<std::string> order;
    if (ValidThemeName(active))
      order.push_back(active + ".ztheme");
    for (const std::string &file : dir_names(themes))
      order.push_back(file);
    Theme source;
    bool found = false;
    for (const std::string &file : order) {
      Theme t;
      if (file.size() <= 7 || file.compare(file.size() - 7, 7, ".ztheme") != 0 ||
          !read_file(themes + "/" + file, kMaxThemeFile, &text) ||
          !Internal::ParseWith(text, &t, nullptr, nullptr, "/data/ZhiThemes/"))
        continue;
      /* the active theme counts even without folders: its cover choices */
      if ((!active.empty() && file == active + ".ztheme") || !t.Str("folders").empty()) {
        source = std::move(t);
        found = true;
        break;
      }
    }
    Layout::Data layout;
    Layout::Report lreport;
    if (found)
      Layout::FromZhi(source.Str("folders"), Internal::BaseName(source.Str("foldersIcon")),
                      source.Str("customTileChoice"), source.Str("customBgChoice"), &layout, &lreport);
    for (const std::string &note : lreport.notes)
      report.notes.push_back("layout: " + note);
    /* folder icons from Assets/folders; an icon that cannot be copied is dropped */
    const std::string icons_from = zhi_root + "/Assets/folders";
    const std::string icons_to = data_root + "/covers/folders";
    auto take_icon = [&](std::string &icon) {
      if (icon.empty())
        return;
      const std::string to = icons_to + "/" + icon;
      if (access(to.c_str(), F_OK) == 0 ||
          (mkdir_tree(icons_to.c_str()) && copy_file(root, icons_from + "/" + icon, to))) {
        ++report.files;
        return;
      }
      report.notes.push_back("layout: folder icon " + icon + " not found; the first game's icon is used");
      icon.clear();
    };
    take_icon(layout.default_icon);
    for (Layout::Folder &f : layout.folders)
      take_icon(f.icon);
    /* the pictures: Assets/customtile and Assets/custombg, names of the cover rule */
    const std::string covers_to = data_root + "/covers";
    for (const char *dir : {"/Assets/customtile", "/Assets/custombg"}) {
      const std::string from = zhi_root + dir;
      for (const std::string &pic : dir_names(from)) {
        if (!Layout::ValidCoverName(pic) || !is_file(from + "/" + pic) ||
            !mkdir_tree(covers_to.c_str()) || access((covers_to + "/" + pic).c_str(), F_OK) == 0)
          continue;
        if (copy_file(root, from + "/" + pic, covers_to + "/" + pic))
          ++report.files;
        else
          ++report.failed;
      }
    }
    if (!layout.folders.empty() || !layout.covers.empty() || !layout.backgrounds.empty() ||
        !layout.default_icon.empty()) {
      std::string error;
      if (!Layout::Write(root, root.starts_with("/user/") ? "shellui" : "util", layout, &error))
        report.notes.push_back("layout not written (" + error + ")");
    }
  }
  return report;
}

} // namespace AkThemes::Store
