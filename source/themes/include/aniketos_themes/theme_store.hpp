#pragma once
#include "aniketos_themes/ztheme.hpp"
#include <string>
#include <vector>

/* Every function takes the themes root as the caller sees it:
   util "/data/AniketosHEN/themes", ShellUI "/user/data/AniketosHEN/themes".
   `data_root` is the matching "/data/AniketosHEN" or "/user/data/AniketosHEN". */
namespace AkThemes::Store {

struct Summary {
  std::string name;
  long long bytes = 0, modified = 0; /* the .ztheme file */
  int wallpapers = 0, icons = 0, fonts = 0;
  bool readable = false;             /* Parse succeeded */
};
std::vector<Summary> List(const std::string &root);
bool Read(const std::string &root, const std::string &name, Theme *out,
          ParseReport *report, std::string *error);
/* backup to .backup/, temp file in .tmp/shellui/ (a root under /user/) or
   .tmp/util/, fsync, rename; makes <name>/ and its kind folders */
bool Write(const std::string &root, const Theme &theme, std::string *error);
bool Create(const std::string &root, const std::string &name,
            const std::string &from /* "" = stock */, std::string *error);
bool Rename(const std::string &root, const std::string &from,
            const std::string &to, std::string *error); /* fixes active.txt */
bool Remove(const std::string &root, const std::string &name,
            std::string *error); /* refuses the active theme */
std::string ActiveName(const std::string &root); /* "" when none */
bool SetActiveName(const std::string &root, const std::string &name, std::string *error);
std::string AssetDir(const std::string &root, const std::string &name, Asset kind);
/* the full path a File value names, "" when empty, invalid or not a media
   file of `kind`: a bare name in <root>/<name>/<kind>/ (Avatars:
   <data_root>/ShellUI/avatars/), or an absolute /data/AniketosHEN/ value in
   one of the kind's media folders (contract r2 3.4); links leading out of
   that folder are refused */
std::string ResolveFile(const std::string &root, const std::string &data_root,
                        const std::string &name, Asset kind, std::string_view value);
struct ImportReport {
  int themes = 0, skipped = 0, files = 0, failed = 0;
  std::vector<std::string> notes; /* plain English, one per problem */
};
/* Copies /data/ZhiThemes/Themes/<Name>.ztheme (re-written by Serialize) and
   their wallpapers/icons/fonts, Assets/avatars into ShellUI/avatars (names
   not taken only). Absolute values
   pointing into the ZhiThemes folder are copied into the theme and become
   bare names. A theme named like a Connect route (ReservedThemeName) is
   imported as <name>_zt. Never overwrites, never touches the source. */
ImportReport ImportZhiThemes(const std::string &root, const std::string &data_root,
                             const std::string &zhi_root);

} // namespace AkThemes::Store
