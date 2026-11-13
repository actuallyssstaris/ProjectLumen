/* Themes r2: the personal Home layout for the Home theme script (contract
 * r2, 4.2) and the folder rows of the tile Options menu (8.3, D26): Add to
 * folder (our pop-up menu with the folders of the game's space and "New
 * folder"), Remove from folder, Rename folder (the system keyboard) and
 * Delete folder (a confirm alert). Each edit reads layout.json again,
 * changes it through the shared helpers, writes it and reloads the theme
 * (and with it Home). */
#include "aniketos_theme/themes/theme_layout.hpp"

#include "aniketos_shell/home/title_info.hpp"
#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "aniketos_shell/system_ui/popup_menu.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_theme/themes/theme_actions.hpp"
#include "aniketos_theme/themes/theme_state.hpp"
#include "aniketos_themes/layout.hpp"
#include "hooked_funcs.hpp"
#include "toolbox_i18n.hpp"

#include <onion/log.h>

#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace ThemeLayout {
namespace {

using toolbox_i18n::tr;
namespace Layout = AkThemes::Layout;

constexpr char kAddUri[] = "OnionHEN?ThemeFolderAdd";
constexpr char kRemoveUri[] = "OnionHEN?ThemeFolderRemove";
constexpr char kRenameUri[] = "OnionHEN?ThemeFolderRename";
constexpr char kDeleteUri[] = "OnionHEN?ThemeFolderDelete";
constexpr size_t kMaxFolderIcons = 512;

std::string data_root() {
  std::string root = ThemeState::ThemesRoot();
  const size_t slash = root.rfind('/');
  return slash == std::string::npos ? root : root.substr(0, slash);
}

std::vector<std::string> folder_icons() {
  std::vector<std::string> names;
  const std::string dir = data_root() + "/covers/folders";
  DIR *d = opendir(dir.c_str());
  if (!d)
    return names;
  while (const dirent *e = readdir(d)) {
    if (names.size() >= kMaxFolderIcons)
      break;
    if (!Layout::ValidFolderIconName(e->d_name))
      continue;
    struct stat st {};
    if (lstat((dir + "/" + e->d_name).c_str(), &st) == 0 && S_ISREG(st.st_mode))
      names.emplace_back(e->d_name);
  }
  closedir(d);
  return names;
}

void js_list(std::string &out, const std::vector<std::string> &list) {
  out += '[';
  for (size_t i = 0; i < list.size(); ++i) {
    if (i)
      out += ',';
    out += JsString(list[i]);
  }
  out += ']';
}

/* the row texts carry the mark themselves (every language) */
std::string marked(const char *key) { return tr(key); }

/* ---- the dialogs (UI thread) ---- */
enum class Step { Idle, Pick, NewName, Rename, Delete };
struct Dialog {
  Step step = Step::Idle;
  std::string title;  /* the game (Add) */
  std::string space;  /* its space */
  std::string folder; /* the folder (Rename, Delete) */
  std::vector<std::string> picks; /* folder names of the pop-up, then "new" */
  uint32_t serial = 0;
  uint64_t prompt = 0;
};
Dialog dialog;

bool read_layout(Layout::Data *data) {
  std::string error;
  Layout::Report report;
  if (Layout::Read(ThemeState::ThemesRoot(), data, &report, &error))
    return true;
  LOG_WARN("[THEMES] folders: layout.json not read: %s", error.c_str());
  notify("%s", tr("home_menu.folder.failed"));
  return false;
}

bool write_layout(const Layout::Data &data, const char *what) {
  std::string error;
  if (!Layout::Write(ThemeState::ThemesRoot(), "shellui", data, &error)) {
    LOG_WARN("[THEMES] folders: %s not saved: %s", what, error.c_str());
    notify("%s", tr("home_menu.folder.failed"));
    return false;
  }
  LOG_INFO("[THEMES] folders: %s", what);
  ThemeState::RequestReload();
  return true;
}

const Layout::Folder *folder_of(const Layout::Data &data, const std::string &title) {
  for (const Layout::Folder &f : data.folders)
    for (const std::string &t : f.titles)
      if (t == title)
        return &f;
  return nullptr;
}

bool offered() {
  const std::shared_ptr<const ThemeState::Snapshot> snap = ThemeState::Current();
  return ThemeState::Active() && snap && snap->folder_menu;
}

/* the folder of the folder tile whose menu the script built: by its index,
   checked against its name (the script sends non-ASCII as '?') */
bool menu_folder(const Layout::Data &data, std::string *name) {
  int index = -1;
  std::string ascii;
  if (!ThemeActions::MenuFolder(&index, &ascii) || index < 0 ||
      index >= static_cast<int>(data.folders.size()))
    return false;
  const std::string &real = data.folders[static_cast<size_t>(index)].name;
  /* the ASCII parts must agree (the script's '?' stand for the rest) */
  std::string a, b;
  for (const char c : real)
    if (static_cast<unsigned char>(c) < 0x80 && c != '?')
      a += c;
  for (const char c : ascii)
    if (c != '?')
      b += c;
  if (a != b)
    return false;
  *name = real;
  return true;
}

void open_pick(const std::string &title) {
  Layout::Data data;
  if (!read_layout(&data))
    return;
  std::string space;
  int in_folder = -1;
  if (!ThemeActions::MenuGame(title, &space, &in_folder))
    space = "game";
  dialog = Dialog();
  dialog.title = title;
  dialog.space = space;
  std::vector<SystemDialogs::MenuEntry> rows;
  const Layout::Folder *current = folder_of(data, title);
  for (const Layout::Folder &f : data.folders) {
    if (f.space != space || &f == current)
      continue;
    rows.push_back({f.name, ""});
    dialog.picks.push_back(f.name);
  }
  rows.push_back({tr("home_menu.folder.new"), ""});
  dialog.picks.push_back(std::string());
  std::string failure;
  SystemDialogs::ClosePopupMenu();
  if (!SystemDialogs::ShowPopupMenu(rows, tr("home_menu.folder.pick"), &failure, nullptr, false, 0)) {
    LOG_WARN("[THEMES] folders: menu: %s", failure.c_str());
    dialog = Dialog();
    return;
  }
  dialog.step = Step::Pick;
  dialog.serial = SystemDialogs::PopupMenuSerial();
}

void open_prompt(Step step, const std::string &text) {
  SystemDialogs::PromptOptions options;
  options.title = tr(step == Step::Rename ? "home_menu.folder.rename_title"
                                          : "home_menu.folder.new");
  options.message = tr("home_menu.folder.name");
  options.positive = tr("home_tabs.save");
  options.negative = tr("home_tabs.cancel");
  options.text = text;
  std::string failure;
  if (!SystemDialogs::ShowPrompt(options, &failure, nullptr, &dialog.prompt)) {
    LOG_WARN("[THEMES] folders: prompt: %s", failure.c_str());
    dialog = Dialog();
    return;
  }
  dialog.step = step;
}

std::string clean_name(const std::string &typed) {
  std::string name;
  for (const char c : typed) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (u < 0x20 || u == 0x7f || c == ';' || c == ':' || c == '|' || c == ',' ||
        c == '\'' || c == '"' || c == '\\')
      continue;
    name += c;
  }
  const size_t first = name.find_first_not_of(' ');
  if (first == std::string::npos)
    return {};
  name = name.substr(first, name.find_last_not_of(' ') - first + 1);
  if (name.size() > 40) {
    size_t cut = 40;
    while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xc0) == 0x80)
      --cut;
    name.resize(cut);
  }
  return name;
}

void add_to(const std::string &folder, const std::string &title, const std::string &space,
            bool create) {
  Layout::Data data;
  if (!read_layout(&data))
    return;
  const bool ok = create ? Layout::NewFolder(&data, folder, space, title)
                         : Layout::AddToFolder(&data, folder, title);
  if (!ok) {
    LOG_WARN("[THEMES] folders: %s not added to '%s'", title.c_str(), folder.c_str());
    notify("%s", tr(create ? "home_menu.folder.full" : "home_menu.folder.failed"));
    return;
  }
  if (!write_layout(data, create ? "new folder" : "game added"))
    return;
  std::string game = AniketosShell::TitleInfo::ReadName(title);
  if (game.empty())
    game = title;
  notify("%s", toolbox_i18n::format("home_menu.folder.added", game.c_str(), folder.c_str()).c_str());
}

void finish_prompt(bool confirmed, const std::string &typed) {
  const Dialog was = dialog;
  dialog = Dialog();
  const std::string name = clean_name(typed);
  if (!confirmed || name.empty())
    return;
  if (was.step == Step::NewName) {
    add_to(name, was.title, was.space, true);
    return;
  }
  Layout::Data data;
  if (!read_layout(&data))
    return;
  if (!Layout::RenameFolder(&data, was.folder, name)) {
    notify("%s", tr("home_menu.folder.failed"));
    return;
  }
  write_layout(data, "folder renamed");
}

} // namespace

std::string Js(const AkThemes::Theme &) {
  Layout::Data data;
  Layout::Report report;
  std::string error;
  if (!Layout::Read(ThemeState::ThemesRoot(), &data, &report, &error)) {
    LOG_WARN("[THEMES] layout.json not used: %s", error.c_str());
    data = Layout::Data();
  } else if (report.dropped) {
    LOG_WARN("[THEMES] layout.json: %d entries left out", report.dropped);
  }
  const std::string root = data_root();
  /* the layout's own object, without its closing brace, then ours */
  std::string layout = Layout::Js(data);
  if (layout.size() < 2 || layout.back() != '}')
    layout = "{";
  else
    layout.pop_back();
  std::string out = layout;
  if (out.size() > 1)
    out += ',';
  out += "dir:" + JsString(root + "/covers/");
  out += ",files:";
  js_list(out, Layout::CoverFiles(root));
  out += ",folderIcons:";
  js_list(out, folder_icons());
  out += ",video:\"\"";
  out += ",strings:{power:" + JsString(tr("vsh.m.power")) +
         ",rest:" + JsString(tr("vsh.themes.power.rest")) +
         ",restart:" + JsString(tr("vsh.themes.power.restart")) +
         ",off:" + JsString(tr("vsh.themes.power.off")) +
         ",trophies:" + JsString(tr("vsh.themes.trophies")) +
         ",folder:" + JsString(tr("home_menu.folder.name")) +
         ",folderRename:" + JsString(marked("home_menu.folder.rename")) +
         ",folderDelete:" + JsString(marked("home_menu.folder.delete")) + "}}";
  return out;
}

std::vector<Row> FolderRows(const std::string &title_id) {
  std::vector<Row> rows;
  if (!AkThemes::ValidTitleId(title_id) || !offered())
    return rows;
  Layout::Data data;
  std::string error;
  if (!Layout::Read(ThemeState::ThemesRoot(), &data, nullptr, &error))
    return rows;
  rows.push_back({"MENU_ID_ANIKETOS_FOLDER_ADD", marked("home_menu.folder.add"), kAddUri});
  if (folder_of(data, title_id))
    rows.push_back({"MENU_ID_ANIKETOS_FOLDER_REMOVE", marked("home_menu.folder.remove"), kRemoveUri});
  return rows;
}

bool HandleFolderRow(const std::string &uri, const std::string &title_id) {
  if (uri != kAddUri && uri != kRemoveUri && uri != kRenameUri && uri != kDeleteUri)
    return false;
  if (!offered() || dialog.step != Step::Idle) {
    LOG_INFO("[THEMES] folders: %s not now", uri.c_str());
    return true;
  }
  if (uri == kAddUri) {
    if (AkThemes::ValidTitleId(title_id))
      open_pick(title_id);
    return true;
  }
  Layout::Data data;
  if (!read_layout(&data))
    return true;
  if (uri == kRemoveUri) {
    if (AkThemes::ValidTitleId(title_id) && Layout::RemoveFromFolders(&data, title_id))
      write_layout(data, "game taken out of its folder");
    return true;
  }
  std::string name;
  if (!menu_folder(data, &name)) {
    LOG_WARN("[THEMES] folders: no folder for %s", uri.c_str());
    return true;
  }
  dialog = Dialog();
  dialog.folder = name;
  if (uri == kRenameUri) {
    open_prompt(Step::Rename, name);
    return true;
  }
  SystemDialogs::AlertOptions options;
  options.title = tr("home_menu.folder.delete");
  options.message = toolbox_i18n::format("home_menu.folder.delete.confirm", name.c_str());
  options.positive = tr("home_tabs.delete_yes");
  options.negative = tr("home_tabs.cancel");
  std::string failure;
  if (!SystemDialogs::ShowAlert(options, &failure)) {
    LOG_WARN("[THEMES] folders: alert: %s", failure.c_str());
    dialog = Dialog();
    return true;
  }
  dialog.step = Step::Delete;
  return true;
}

void Tick() {
  ThemeActions::Tick();
  switch (dialog.step) {
  case Step::Idle:
    return;
  case Step::Pick: {
    if (SystemDialogs::PopupMenuSerial() != dialog.serial) {
      dialog = Dialog(); /* another menu took the screen */
      return;
    }
    int index = -1;
    if (!SystemDialogs::PollPopupMenu(&index)) {
      if (SystemDialogs::PopupMenuDismissed() || !SystemDialogs::PopupMenuOpen())
        dialog = Dialog();
      return;
    }
    if (index < 0 || index >= static_cast<int>(dialog.picks.size())) {
      dialog = Dialog();
      return;
    }
    const std::string folder = dialog.picks[static_cast<size_t>(index)];
    if (folder.empty()) {
      open_prompt(Step::NewName, "");
      return;
    }
    const Dialog was = dialog;
    dialog = Dialog();
    add_to(folder, was.title, was.space, false);
    return;
  }
  case Step::NewName:
  case Step::Rename: {
    bool confirmed = false;
    std::string typed;
    if (SystemDialogs::PollPrompt(dialog.prompt, &confirmed, &typed))
      finish_prompt(confirmed, typed);
    else if (!SystemDialogs::PromptPending(dialog.prompt))
      dialog = Dialog();
    return;
  }
  case Step::Delete: {
    int result = -1;
    if (!SystemDialogs::PollAlert(&result))
      return;
    const std::string name = dialog.folder;
    dialog = Dialog();
    if (result != 0)
      return;
    Layout::Data data;
    if (read_layout(&data) && Layout::DeleteFolder(&data, name))
      write_layout(data, "folder deleted");
    return;
  }
  }
}

} // namespace ThemeLayout
