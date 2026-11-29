#pragma once

/* Remote control API, save games (/api/v1/saves): the pure rules, shared by
 * util (connect/api/saves.cpp, connect/saves_archive.cpp) and host-tested in
 * util/tests/test_remote_saves.cpp. Every name from the web or from a zip is
 * checked here before it becomes part of a path. */

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace remote_saves {

/* The manifest file at the top of our zips, beside the <TITLE>/ folder. */
constexpr const char *kManifest = "lumen-save.json";
constexpr const char *kLegacyManifest = "aniketos-save.json"; /* zips from older builds */
constexpr size_t kMaxManifest = 64 * 1024;
constexpr size_t kMaxEntries = 512;
constexpr uint64_t kMaxFile = 4ull << 30;  /* one image */
constexpr uint64_t kMaxTotal = 8ull << 30; /* one title's save, and an upload */
/* Left free on /data or /user after a backup, upload or restore. */
constexpr uint64_t kFreeMargin = 256ull << 20;

/* A user's folder name under /user/home: 8 lowercase hex digits. */
inline bool valid_user(std::string_view u) {
  if (u.size() != 8)
    return false;
  for (char c : u)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  return true;
}

/* A backup folder name: YYYY-MM-DD_HHMMSS (UTC), optionally -auto (taken
   before a restore) or -upload (sent from a browser). */
inline bool valid_stamp(std::string_view s) {
  static const char kShape[] = "dddd-dd-dd_dddddd";
  if (s.size() < 17)
    return false;
  for (size_t i = 0; i < 17; ++i)
    if (kShape[i] == 'd' ? !(s[i] >= '0' && s[i] <= '9') : s[i] != kShape[i])
      return false;
  const std::string_view rest = s.substr(17);
  return rest.empty() || rest == "-auto" || rest == "-upload";
}

inline std::string make_stamp(time_t t, const char *suffix = "") {
  struct tm tm {};
  gmtime_r(&t, &tm);
  char out[40];
  std::snprintf(out, sizeof(out), "%04d-%02d-%02d_%02d%02d%02d%s", tm.tm_year + 1900,
                tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, suffix);
  return out;
}

/* A save directory (slot) name: 1..32 of A-Z a-z 0-9 _ - (the system's own
   save directory names; never a dot, so never "." or ".."). */
inline bool valid_slot(std::string_view s) {
  if (s.empty() || s.size() > 32)
    return false;
  for (char c : s)
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
          c == '_' || c == '-'))
      return false;
  return true;
}

/* The only files a title's save folder holds: sdimg_<slot> (both consoles,
   the system's own copies sdimg_sce_bu_<slot> included) and, on PS4,
   <slot>.bin, the image's sealed key. *slot gets <slot>. */
enum class Kind { None, Image, Key };
inline Kind file_kind(std::string_view name, bool ps4, std::string *slot = nullptr) {
  if (name.substr(0, 6) == "sdimg_" && valid_slot(name.substr(6))) {
    if (slot)
      *slot = std::string(name.substr(6));
    return Kind::Image;
  }
  if (ps4 && name.size() > 4 && name.substr(name.size() - 4) == ".bin" &&
      valid_slot(name.substr(0, name.size() - 4))) {
    if (slot)
      *slot = std::string(name.substr(0, name.size() - 4));
    return Kind::Key;
  }
  return Kind::None;
}

/* The system's backup copy of a slot (sdimg_sce_bu_<slot>): kept with the
   save, not listed as a slot of its own. */
inline bool backup_copy(std::string_view slot) { return slot.substr(0, 7) == "sce_bu_"; }

/* What a zip's entries make: the files to put into <TITLE>/ in order. */
struct Entry {
  std::string name;
  uint64_t size = 0;
  bool dir = false, link = false, encrypted = false, supported = true;
};
struct Plan {
  std::string error;              /* empty = fine */
  std::vector<size_t> files;      /* entry indexes, each a file for <TITLE>/ */
  std::vector<std::string> names; /* their file names */
  long manifest = -1;             /* entry index of aniketos-save.json */
  bool ps4 = false;
  uint64_t total = 0;
};

/* Finder and Explorer leftovers that may ride along in a zip. */
inline bool junk(std::string_view name) {
  if (name.substr(0, 9) == "__MACOSX/")
    return true;
  const size_t slash = name.rfind('/');
  const std::string_view base = slash == std::string_view::npos ? name : name.substr(slash + 1);
  return base == ".DS_Store" || base == "Thumbs.db" || base == "desktop.ini";
}

/* Checks a zip for title @title: exactly the <title>/ folder, flat, only save
   files (PS4 images each with their key and the other way round, once
   @ps4_target or a .bin says PS4), plus at most our manifest at the top;
   nothing else, nothing linked, encrypted or too big. */
inline Plan plan_zip(const std::vector<Entry> &entries, const std::string &title, bool ps4_target) {
  Plan p;
  const std::string folder = title + "/";
  if (entries.empty() || entries.size() > kMaxEntries) {
    p.error = "The zip is empty or holds too many files.";
    return p;
  }
  bool ps4 = ps4_target;
  for (const Entry &e : entries)
    if (!e.dir && e.name.size() > folder.size() && e.name.compare(0, folder.size(), folder) == 0 &&
        file_kind(std::string_view(e.name).substr(folder.size()), true) == Kind::Key)
      ps4 = true;
  if (ps4 && !ps4_target) {
    p.error = "This is a PS4 save (it has .bin keys), but the game's saves are PS5 ones.";
    return p;
  }
  p.ps4 = ps4;
  std::set<std::string> seen, images, keys;
  for (size_t i = 0; i < entries.size(); ++i) {
    const Entry &e = entries[i];
    if (junk(e.name))
      continue;
    if (e.dir) {
      if (e.name != folder) {
        p.error = "Unexpected folder in the zip: " + e.name;
        return p;
      }
      continue;
    }
    if (e.name == kManifest || e.name == kLegacyManifest) {
      if (p.manifest >= 0 || e.size > kMaxManifest || e.link || e.encrypted || !e.supported) {
        p.error = "The zip's lumen-save.json is not a valid one.";
        return p;
      }
      p.manifest = static_cast<long>(i);
      continue;
    }
    if (e.name.size() <= folder.size() || e.name.compare(0, folder.size(), folder) != 0) {
      p.error = "Everything must be inside the " + folder + " folder: " + e.name;
      return p;
    }
    const std::string base = e.name.substr(folder.size());
    std::string slot;
    const Kind kind = file_kind(base, ps4, &slot);
    if (kind == Kind::None) {
      p.error = "Not a save file: " + e.name;
      return p;
    }
    if (e.link || e.encrypted || !e.supported) {
      p.error = "Linked, encrypted or unsupported entry: " + e.name;
      return p;
    }
    if (e.size > kMaxFile || p.total + e.size > kMaxTotal) {
      p.error = "The save is too big.";
      return p;
    }
    if (!seen.insert(base).second) {
      p.error = "The zip names a file twice: " + e.name;
      return p;
    }
    (kind == Kind::Image ? images : keys).insert(slot);
    p.total += e.size;
    p.files.push_back(i);
    p.names.push_back(base);
  }
  if (images.empty()) {
    p.error = "The zip holds no save image (sdimg_...) in " + folder;
    return p;
  }
  if (ps4 && images != keys) {
    p.error = "Each PS4 save image needs its .bin key and the other way round.";
    return p;
  }
  return p;
}

/* What a restore of a backup made by @backup_user on @backup_console into
   @user on @console allows: "" = fine, else the refusal. Images are sealed
   for one console and one account: another user or console cannot open
   them. An empty field (a zip from another tool) is not known: allowed only
   with @force. */
inline std::string restore_refusal(const std::string &backup_user, const std::string &backup_console,
                                   const std::string &user, const std::string &console, bool force) {
  if (!backup_console.empty() && !console.empty() && backup_console != console)
    return "other_console";
  if (!backup_user.empty() && backup_user != user)
    return "other_user";
  if ((backup_console.empty() || backup_user.empty()) && !force)
    return "unverified";
  return "";
}

} // namespace remote_saves
