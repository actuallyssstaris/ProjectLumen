#pragma once
/* Themes r2: the personal Home layout (folders, game order, cover choices),
   shared by ShellUI and util. Format: themes contract r2, section 3.2. */
#include <string>
#include <string_view>
#include <vector>
#include <map>

namespace AkThemes::Layout {

struct Folder {
  std::string name, space = "game", icon, color;
  int pos = -1;        /* -1 = the theme's foldersPosition */
  double alpha = -1;   /* -1 = null (the theme's foldersAlpha) */
  std::vector<std::string> titles;
};
struct Data {
  std::vector<Folder> folders;
  std::string default_icon;
  std::vector<std::string> order_game, order_media;
  std::map<std::string, std::map<std::string, int>> covers; /* title -> fmt -> n */
  std::map<std::string, int> backgrounds;                   /* title -> n */
};
struct Report { int dropped = 0; std::vector<std::string> notes; };

constexpr size_t kMaxFile = 256u << 10;
bool ValidCoverName(std::string_view name);
bool ValidFolderIconName(std::string_view name);
bool ValidFolderName(std::string_view name);

/* JSON text -> Data; false only for bad JSON, size or format != 1 */
bool Parse(std::string_view json, Data *out, Report *report, std::string *error);
std::string Serialize(const Data &data);                      /* pretty, LF, UTF-8 */
/* root = themes root as the caller sees it; side = "util" | "shellui" (temp folder) */
bool Read(const std::string &root, Data *out, Report *report, std::string *error);
bool Write(const std::string &root, const std::string &side, const Data &data, std::string *error);
std::string ETag(const std::string &root);                    /* "" when missing */
/* ASCII JS object literal for the page scripts (strings \uXXXX-escaped):
   {folders:[{name,space,pos,icon,color,alpha,titles:[...]}],defaultIcon,order:{game:[],media:[]},covers:{},backgrounds:{}} */
std::string Js(const Data &data);
/* Zhi's personal fields -> Data (3.2) */
void FromZhi(std::string_view folders, std::string_view folders_icon,
             std::string_view tile_choice, std::string_view bg_choice, Data *out, Report *report);
/* Folder edits used by ShellUI's Options rows (each keeps the rules of 3.2) */
bool AddToFolder(Data *d, const std::string &folder, const std::string &title);   /* moves it out of any other */
bool RemoveFromFolders(Data *d, const std::string &title);
bool NewFolder(Data *d, const std::string &name, const std::string &space, const std::string &first_title);
bool RenameFolder(Data *d, const std::string &from, const std::string &to);
bool DeleteFolder(Data *d, const std::string &name);
/* covers library: the files in <data_root>/covers matching the rule, sorted */
std::vector<std::string> CoverFiles(const std::string &data_root);
}
