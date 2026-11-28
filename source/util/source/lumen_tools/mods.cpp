#include "lumen_tools/mods.hpp"

#include "onion_cjson.hpp"

#include <onion/log.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace lumen::mods {
namespace {

constexpr const char *kRoot = "/data/lumen/mods";
constexpr const char *kBackup = "/data/lumen/mods/.backup";
/* GoldHEN's AFR plugin reads replacement files for PS4 games from here. */
constexpr const char *kAfrRoot = "/data/GoldHEN/AFR";
/* PS5 games: staged for the file loader, not read by anything yet. */
constexpr const char *kStageRoot = "/data/lumen/mods/.active";
constexpr const char *kPatchRoot = "/data/user/patches";
constexpr size_t kMaxText = 4 * 1024 * 1024;

std::mutex s_mutex;

bool valid_title(const std::string &id) {
  if (id.size() != 9)
    return false;
  for (size_t i = 0; i < 4; ++i)
    if (!std::isupper(static_cast<unsigned char>(id[i])))
      return false;
  for (size_t i = 4; i < 9; ++i)
    if (!std::isdigit(static_cast<unsigned char>(id[i])))
      return false;
  return true;
}

bool valid_name(const std::string &name) {
  return !name.empty() && name.size() < 128 && name[0] != '.' &&
         name.find('/') == std::string::npos &&
         name.find("..") == std::string::npos;
}

bool is_dir(const std::string &path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool is_file(const std::string &path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::vector<std::string> entries(const std::string &dir, bool dirs) {
  std::vector<std::string> out;
  if (DIR *d = opendir(dir.c_str())) {
    while (const dirent *e = readdir(d)) {
      const std::string name = e->d_name;
      if (name == "." || name == "..")
        continue;
      if (is_dir(dir + "/" + name) == dirs)
        out.push_back(name);
    }
    closedir(d);
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string read_text(const std::string &path) {
  std::string out;
  if (FILE *f = std::fopen(path.c_str(), "rb")) {
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < kMaxText)
      out.append(buf, n);
    std::fclose(f);
  }
  return out;
}

bool write_text(const std::string &path, const std::string &text) {
  const std::string temp = path + ".tmp";
  FILE *f = std::fopen(temp.c_str(), "wb");
  if (!f)
    return false;
  const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
  std::fclose(f);
  return ok && rename(temp.c_str(), path.c_str()) == 0;
}

void mkdirs(const std::string &path) {
  for (size_t i = 1; i < path.size(); ++i)
    if (path[i] == '/')
      mkdir(path.substr(0, i).c_str(), 0777);
  mkdir(path.c_str(), 0777);
}

/* The mods that are on for a game, in load order. */
std::vector<std::string> enabled(const std::string &titleid) {
  std::vector<std::string> out;
  onion_cjson::Root root(read_text(std::string(kRoot) + "/" + titleid + "/enabled.json"));
  const cJSON *item = nullptr;
  if (!root || !cJSON_IsArray(root.get()))
    return out;
  cJSON_ArrayForEach(item, root.get()) {
    if (cJSON_IsString(item) && valid_name(item->valuestring))
      out.push_back(item->valuestring);
  }
  return out;
}

bool save_enabled(const std::string &titleid, const std::vector<std::string> &on) {
  cJSON *list = cJSON_CreateArray();
  for (const std::string &name : on)
    cJSON_AddItemToArray(list, cJSON_CreateString(name.c_str()));
  return write_text(std::string(kRoot) + "/" + titleid + "/enabled.json",
                    onion_cjson::print_owned(list));
}

/* Every file under dir, as paths relative to it. */
void walk(const std::string &dir, const std::string &prefix,
          std::vector<std::string> &out) {
  for (const std::string &name : entries(dir, false))
    out.push_back(prefix + name);
  for (const std::string &name : entries(dir, true))
    walk(dir + "/" + name, prefix + name + "/", out);
}

bool place(const std::string &from, const std::string &to) {
  unlink(to.c_str());
  if (link(from.c_str(), to.c_str()) == 0)
    return true;
  const std::string text = read_text(from);
  return write_text(to, text);
}

/* Replaces the files a previous apply staged with the new set. */
void stage_files(const std::string &titleid, const std::vector<std::string> &on) {
  const bool ps4 = titleid.compare(0, 4, "CUSA") == 0;
  const std::string dest = std::string(ps4 ? kAfrRoot : kStageRoot) + "/" + titleid;
  const std::string manifest = std::string(kRoot) + "/" + titleid + "/.staged";

  std::string old = read_text(manifest);
  for (size_t at = 0; at < old.size();) {
    size_t end = old.find('\n', at);
    if (end == std::string::npos)
      end = old.size();
    const std::string rel = old.substr(at, end - at);
    if (!rel.empty() && rel.find("..") == std::string::npos)
      unlink((dest + "/" + rel).c_str());
    at = end + 1;
  }

  std::string staged;
  for (const std::string &mod : on) {
    const std::string files = std::string(kRoot) + "/" + titleid + "/" + mod + "/files";
    if (!is_dir(files))
      continue;
    std::vector<std::string> list;
    walk(files, "", list);
    for (const std::string &rel : list) {
      const std::string to = dest + "/" + rel;
      mkdirs(to.substr(0, to.find_last_of('/')));
      if (place(files + "/" + rel, to))
        staged += rel + "\n";
    }
  }
  write_text(manifest, staged);
}

/* The Metadata blocks of a patch file. */
std::string metadata_blocks(const std::string &xml) {
  std::string out;
  for (size_t at = 0; (at = xml.find("<Metadata", at)) != std::string::npos;) {
    const size_t end = xml.find("</Metadata>", at);
    if (end == std::string::npos)
      break;
    out += "    " + xml.substr(at, end + 11 - at) + "\n";
    at = end + 11;
  }
  return out;
}

/* Merges the enabled patch mods into ps-patch-system's file for the game.
   The file that was there first is kept and put back when no mod needs it. */
void merge_patches(const std::string &titleid, const std::vector<std::string> &on) {
  const bool ps4 = titleid.compare(0, 4, "CUSA") == 0;
  const std::string dir = std::string(kPatchRoot) + (ps4 ? "/xml_orbis" : "/xml_prospero");
  const std::string target = dir + "/" + titleid + ".xml";
  const std::string backup = std::string(kBackup) + "/" + titleid + ".xml";
  const std::string marker = std::string(kBackup) + "/" + titleid + ".lumen";

  std::string blocks;
  for (const std::string &mod : on)
    blocks += metadata_blocks(
        read_text(std::string(kRoot) + "/" + titleid + "/" + mod + "/patch.xml"));

  const bool merged_before = is_file(marker);
  if (blocks.empty()) {
    if (merged_before) {
      if (is_file(backup))
        rename(backup.c_str(), target.c_str());
      else
        unlink(target.c_str());
      unlink(marker.c_str());
    }
    return;
  }

  mkdirs(kBackup);
  mkdirs(dir);
  if (!merged_before && is_file(target))
    place(target, backup);
  std::string base = is_file(backup) ? read_text(backup) : std::string{};
  if (base.find("</Patch>") == std::string::npos)
    base = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<Patch>\n    <TitleID>\n"
           "        <ID>" + titleid + "</ID>\n    </TitleID>\n</Patch>\n";
  const size_t close = base.rfind("</Patch>");
  base.insert(close, "    <!-- Lumen mods -->\n" + blocks);
  if (write_text(target, base))
    write_text(marker, "1");
}

bool apply_locked(const std::string &titleid) {
  if (!valid_title(titleid))
    return false;
  const std::vector<std::string> on = enabled(titleid);
  stage_files(titleid, on);
  merge_patches(titleid, on);
  LOG_INFO("mods: applied %s with %zu mods", titleid.c_str(), on.size());
  return true;
}

} // namespace

std::string list_json() {
  std::lock_guard<std::mutex> lock(s_mutex);
  cJSON *out = cJSON_CreateObject();
  cJSON *games = cJSON_AddArrayToObject(out, "games");
  for (const std::string &titleid : entries(kRoot, true)) {
    if (!valid_title(titleid))
      continue;
    const std::vector<std::string> on = enabled(titleid);
    cJSON *game = cJSON_CreateObject();
    cJSON_AddStringToObject(game, "id", titleid.c_str());
    cJSON *mods = cJSON_AddArrayToObject(game, "mods");
    for (const std::string &mod : entries(std::string(kRoot) + "/" + titleid, true)) {
      if (!valid_name(mod))
        continue;
      const std::string dir = std::string(kRoot) + "/" + titleid + "/" + mod;
      onion_cjson::Root meta(read_text(dir + "/mod.json"));
      auto field = [&](const char *key, const char *fallback) {
        return meta ? std::string(onion_cjson::string_item(meta.get(), key, fallback))
                    : std::string(fallback);
      };
      cJSON *item = cJSON_CreateObject();
      cJSON_AddStringToObject(item, "id", mod.c_str());
      cJSON_AddStringToObject(item, "name", field("name", mod.c_str()).c_str());
      cJSON_AddStringToObject(item, "version", field("version", "").c_str());
      cJSON_AddStringToObject(item, "author", field("author", "").c_str());
      cJSON_AddStringToObject(item, "about", field("about", "").c_str());
      cJSON_AddBoolToObject(item, "files", is_dir(dir + "/files"));
      cJSON_AddBoolToObject(item, "patch", is_file(dir + "/patch.xml"));
      cJSON_AddBoolToObject(item, "enabled",
                            std::find(on.begin(), on.end(), mod) != on.end());
      cJSON_AddItemToArray(mods, item);
    }
    cJSON_AddItemToArray(games, game);
  }
  return onion_cjson::print_owned(out);
}

bool toggle(const std::string &argument) {
  std::lock_guard<std::mutex> lock(s_mutex);
  const size_t slash = argument.find('/');
  if (slash == std::string::npos)
    return false;
  const std::string titleid = argument.substr(0, slash);
  const std::string mod = argument.substr(slash + 1);
  if (!valid_title(titleid) || !valid_name(mod) ||
      !is_dir(std::string(kRoot) + "/" + titleid + "/" + mod))
    return false;
  std::vector<std::string> on = enabled(titleid);
  const auto found = std::find(on.begin(), on.end(), mod);
  if (found == on.end())
    on.push_back(mod);
  else
    on.erase(found);
  return save_enabled(titleid, on) && apply_locked(titleid);
}

bool apply(const std::string &titleid) {
  std::lock_guard<std::mutex> lock(s_mutex);
  return apply_locked(titleid);
}

} // namespace lumen::mods
