/* The Shell Menu over the web remote (remote/shellmenu_remote.cpp, research
 * note R2). A page is build_page() as JSON; a change goes through the same
 * change_option()/activate() a press on the TV takes, so every side effect
 * runs, as Sweety's follow_inputs() does. UI thread only. */
namespace {

struct RemotePageName {
  const char *name;
  Page page;
};

constexpr RemotePageName kRemotePages[] = {
    {"root", Page::Main},
    {"console", Page::ConsoleManagement},
    {"information", Page::Information},
    {"hidden_apps", Page::HiddenApps},
    {"power", Page::Power},
    {"fan", Page::Fan},
    {"power_indicator", Page::PowerIndicator},
    {"buzzer", Page::Buzzer},
    {"controller", Page::Controller},
    {"controller_animations", Page::ControllerAnimations},
    {"controller_vibration", Page::ControllerVibration},
    {"controller_leds", Page::ControllerLeds},
    {"home", Page::HomeScreen},
    {"home_background", Page::HomeVideo},
    {"home_bg_video", Page::HomeBgVideo},
    {"home_bg_image", Page::HomeBgImage},
    {"home_bg_effects", Page::HomeBgEffects},
    {"home_particles", Page::HomeParticles},
    {"clock", Page::ShellClock},
    {"home_tabs", Page::HomeTabs},
    {"home_tab_detail", Page::HomeTabDetail},
    {"tiles", Page::ShellTiles},
    {"home_profile", Page::HomeProfile},
    {"themes", Page::Themes}, /* Themes */
    {"system_look", Page::SystemCustomize},
    {"global_theme", Page::GlobalCustomization},
    {"system_background", Page::ShellBackground},
    {"outlines", Page::ShellOutline},
    {"panels", Page::ShellUIPanels},
    {"icon_color", Page::IconColor},
    {"overlays", Page::OSD},
    {"home_osd", Page::HomeScreenOSD},
    {"home_osd_settings", Page::HomeScreenOSDSettings},
    {"performance_osd", Page::PerformanceOSD},
    {"menu_look", Page::Customize},
    {"menu_colors", Page::Colors},
    {"size_position", Page::ScalePosition},
    {"keyboard", Page::Keyboard},
    {"debug", Page::Debug},
    {"settings", Page::Settings},
};
static_assert(std::size(kRemotePages) == static_cast<size_t>(Page::Settings) + 1,
              "every page has a remote name");

/* A page as the web names it: "home_tab_detail" takes the tab after a dot
   (".games", ".media" or a custom slot ".0"). */
struct RemotePageRequest {
  Page page = Page::Main;
  HomeTabDetailState tab{};
};

bool parse_remote_page(const std::string &text, RemotePageRequest &out) {
  const std::string name = text.substr(0, text.find('.'));
  const std::string tab =
      text.find('.') == std::string::npos ? "" : text.substr(text.find('.') + 1);
  if (name.empty() || name == "main") {
    out.page = Page::Main;
    return tab.empty();
  }
  for (const RemotePageName &entry : kRemotePages)
    if (name == entry.name) {
      out.page = entry.page;
      if (entry.page != Page::HomeTabDetail)
        return tab.empty();
      if (tab == "games" || tab == "media") {
        out.tab.kind = tab == "games" ? HomeTabDetailKind::Games
                                      : HomeTabDetailKind::Media;
        return true;
      }
      if (tab.size() != 1 || tab[0] < '0' ||
          tab[0] >= '0' + HomeTabsStore::kMaxCustomTabs)
        return false;
      out.tab.kind = HomeTabDetailKind::Custom;
      out.tab.slot = tab[0] - '0';
      return true;
    }
  return false;
}

const char *remote_page_name(Page page) {
  return kRemotePages[static_cast<size_t>(page)].name;
}

/* Where a submenu row leads, as a page name. */
std::string remote_target(const Option &option) {
  std::string name = remote_page_name(option.target);
  if (option.target != Page::HomeTabDetail)
    return name;
  switch (option.id) {
  case OptionId::HomeTabOpenGames: return name + ".games";
  case OptionId::HomeTabOpenMedia: return name + ".media";
  default: return name + "." + std::to_string(option.payload);
  }
}

/* A row's identity on its page: the option, and its tab or title id. */
std::string remote_row_key(const Option &option) {
  std::string key = std::to_string(static_cast<int>(option.id));
  if (option.payload)
    key += "." + std::to_string(option.payload);
  if (!option.external_key.empty())
    key += "." + option.external_key;
  return key;
}

/* The page as the remote sees it: its own tab, identifiers always masked
   (they are the Console tab's, after an approval on the TV). */
class RemoteView {
public:
  explicit RemoteView(const RemotePageRequest &request)
      : tab_(s_home_tab_detail), serial_(s_show_serial) {
    if (request.page == Page::HomeTabDetail)
      s_home_tab_detail = request.tab;
    s_show_serial = false;
    s_remote_view = true;
  }
  ~RemoteView() {
    s_home_tab_detail = tab_;
    s_show_serial = serial_;
    s_remote_view = false;
  }

private:
  HomeTabDetailState tab_;
  bool serial_;
};

enum class RemoteRowFlag { None, Trusted, Danger, Reveal, Identity, Disconnects };

/* R2 (c): dialogs and the keyboard on the TV, and actions that end the
   session or wipe the settings. */
RemoteRowFlag remote_flag(const Option &option) {
  switch (option.id) {
  case OptionId::RevealSerialNumber: /* the web shows the Console tab's identity */
    return RemoteRowFlag::Identity;
  case OptionId::HomeTabDelete: /* the web asks instead of the TV's alert */
    return RemoteRowFlag::Danger;
  case OptionId::DevkitOverlayInfo: /* switching it on: the web warns instead */
    return g_settings.devkit_overlay_info ? RemoteRowFlag::None
                                          : RemoteRowFlag::Reveal;
  case OptionId::RestMode:
  case OptionId::RebootConsole:
  case OptionId::PowerOff:
  case OptionId::RestartShell:
  case OptionId::UnloadStack:
    return RemoteRowFlag::Disconnects;
  case OptionId::ResetConfig:
  case OptionId::ThemesRebuild: /* Themes: rewrites Aniketos.ztheme */
    return RemoteRowFlag::Danger;
  /* Home (or its presence badge) reloads behind them */
  case OptionId::ShellTilesCircular:
  case OptionId::GameIconsEnabled:
  case OptionId::HomeHideApps:
  case OptionId::HomeTabIcons:
  case OptionId::ShellTilesCornerRadius:
  case OptionId::HenButtonIcon:
  case OptionId::LogoColorEnabled:
  case OptionId::ColorLogo:
  case OptionId::HomePresenceDot:
  case OptionId::RefreshHome:
  case OptionId::HiddenAppShow:
  case OptionId::HiddenAppsShowAll:
  case OptionId::HomeTabToggle:
  case OptionId::HomeTabMoveLeft:
  case OptionId::HomeTabMoveRight:
  case OptionId::HomeTabRestoreDefaults:
  case OptionId::CustomizationEnabled:
  case OptionId::ThemesEnabled: /* Themes: Home reloads with or without it */
  case OptionId::ThemesChoice:
  case OptionId::HomeTabCreate:
  case OptionId::HomeTabRename:
  case OptionId::HomeTabIcon:
  case OptionId::HomeTabRenameGames:
  case OptionId::HomeTabRenameMedia:
  case OptionId::HomeTabIconGames:
  case OptionId::HomeTabIconMedia:
    return RemoteRowFlag::Trusted;
  default:
    return RemoteRowFlag::None;
  }
}

/* Home tab rows the TV asks with its keyboard: the web sends the text. A
   "name" (empty: the default name) or an "icon", one of the console's glyphs
   as text (empty: the default icon). */
const char *remote_input(OptionId id) {
  switch (id) {
  case OptionId::HomeTabCreate:
  case OptionId::HomeTabRename:
  case OptionId::HomeTabRenameGames:
  case OptionId::HomeTabRenameMedia:
    return "name";
  case OptionId::HomeTabIcon:
  case OptionId::HomeTabIconGames:
  case OptionId::HomeTabIconMedia:
    return "icon";
  default:
    return nullptr;
  }
}

/* What a text row holds now, for the web's field. */
std::string remote_input_text(const Option &option) {
  const int slot = static_cast<int>(option.payload);
  switch (option.id) {
  case OptionId::HomeTabRename: return HomeTabsStore::SlotName(slot);
  case OptionId::HomeTabIcon: return HomeTabsStore::SlotIcon(slot);
  case OptionId::HomeTabRenameGames:
    return HomeTabs::TabName(HomeTabs::StockTab::Games);
  case OptionId::HomeTabRenameMedia:
    return HomeTabs::TabName(HomeTabs::StockTab::Media);
  case OptionId::HomeTabIconGames:
    return HomeTabs::StockIcon(HomeTabs::StockTab::Games);
  case OptionId::HomeTabIconMedia:
    return HomeTabs::StockIcon(HomeTabs::StockTab::Media);
  default: return {};
  }
}

/* A Home tab create/rename/icon/delete with the web's text, without the TV's
   prompt or alert. */
bool remote_home_tab(const Option &option, const std::string &text,
                     std::string &error) {
  const int slot = static_cast<int>(option.payload);
  const HomeTabs::StockTab stock =
      option.id == OptionId::HomeTabRenameGames ||
              option.id == OptionId::HomeTabIconGames
          ? HomeTabs::StockTab::Games
          : HomeTabs::StockTab::Media;
  bool done = true;
  switch (option.id) {
  case OptionId::HomeTabCreate:
    done = HomeTabsStore::CreateNamed(slot, text);
    error = "row_gone"; /* the slot was taken meanwhile */
    break;
  case OptionId::HomeTabRename:
    done = HomeTabsStore::RenameSlot(slot, text);
    error = "row_gone";
    break;
  case OptionId::HomeTabDelete:
    done = HomeTabsStore::DeleteSlot(slot);
    error = "row_gone";
    break;
  case OptionId::HomeTabIcon:
    done = HomeTabsStore::SetSlotIcon(slot, text);
    error = HomeTabsStore::SlotUsed(slot) ? "invalid_icon" : "row_gone";
    break;
  case OptionId::HomeTabRenameGames:
  case OptionId::HomeTabRenameMedia:
    HomeTabs::RenameStock(stock, text);
    break;
  default: /* HomeTabIconGames, HomeTabIconMedia */
    done = HomeTabs::SetStockIcon(stock, text);
    error = "invalid_icon";
    break;
  }
  if (done)
    error.clear();
  return done;
}

std::string remote_hex(const AniketosTheme::RGB &rgb) {
  char text[8];
  std::snprintf(text, sizeof(text), "#%02x%02x%02x", theme_channel(rgb.r),
                theme_channel(rgb.g), theme_channel(rgb.b));
  return text;
}

bool parse_remote_hex(const std::string &text, AniketosTheme::RGB &out) {
  if (text.size() != 7 || text[0] != '#')
    return false;
  int channels[3];
  for (int i = 0; i < 3; ++i) {
    char *end = nullptr;
    const std::string pair = text.substr(1 + i * 2, 2);
    channels[i] = static_cast<int>(std::strtol(pair.c_str(), &end, 16));
    if (!std::isxdigit(static_cast<unsigned char>(pair[0])) ||
        !std::isxdigit(static_cast<unsigned char>(pair[1])) || *end)
      return false;
  }
  out = rgb_of(channels[0], channels[1], channels[2]);
  return true;
}

/* The names a choice can take, for the options whose setting is not simply
   the index (SweetyNative::choice_names says which are). */
std::vector<std::string> remote_choice_labels(Page page, size_t row,
                                              const Option &option) {
  std::vector<std::string> names;
  const auto files = [&names](const std::vector<std::string> &list) {
    for (const std::string &file : list)
      names.push_back(AniketosUI::FileName(file));
  };
  switch (option.id) {
  case OptionId::MenuThemeSelector:
    for (int theme : kThemeChoices)
      names.push_back(theme_display_name(theme));
    break;
  case OptionId::MenuAppearanceSelector:
    names = {tr("vsh.appearance.dark"), tr("vsh.appearance.light")};
    break;
  case OptionId::PerformanceOverlayPosition:
    names = {tr("vsh.pos.top"), tr("vsh.pos.bottom")};
    break;
  case OptionId::HomeVideoFile: files(HomeVideo::Videos()); break;
  case OptionId::HomeImageFile: files(HomeVideo::Images()); break;
  case OptionId::AccountAvatarFile: files(AccountAvatar::Files()); break;
  case OptionId::CustomFontFile:
    files(AniketosTheme::CustomFont::Files());
    break;
  default: {
    int chosen = 0;
    if (!SweetyNative::choice_names(page, row, option, names, chosen))
      names.clear();
    break;
  }
  }
  if (static_cast<int>(names.size()) != option.string_count)
    names.clear(); /* the web then steps with "<" and ">" */
  return names;
}

uint64_t s_remote_rev = 0;

std::string remote_page_json(const std::string &requested,
                             const RemotePageRequest &request) {
  const std::vector<Option> options = build_page(request.page);
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "page", requested.c_str());
  cJSON_AddStringToObject(out, "title", page_title(request.page));
  cJSON_AddNumberToObject(out, "rev", static_cast<double>(s_remote_rev));
  cJSON *rows = cJSON_AddArrayToObject(out, "rows");
  for (size_t index = 0; index < options.size(); ++index) {
    const Option &option = options[index];
    cJSON *row = cJSON_CreateObject();
    cJSON_AddStringToObject(row, "title", option.title.c_str());
    if (option.type != OptionType::Submenu && option.type != OptionType::Value)
      cJSON_AddStringToObject(row, "id", remote_row_key(option).c_str());
    switch (option.type) {
    case OptionType::Submenu:
      cJSON_AddStringToObject(row, "type", "submenu");
      cJSON_AddStringToObject(row, "target", remote_target(option).c_str());
      break;
    case OptionType::Toggle:
      if (option.id == OptionId::MenuMove) { /* the stick's job: a pad on the web */
        cJSON_AddStringToObject(row, "type", "position");
        cJSON_AddNumberToObject(row, "x", g_settings.vsh_menu_x);
        cJSON_AddNumberToObject(row, "y", g_settings.vsh_menu_y);
        cJSON_AddNumberToObject(row, "width", s_viewport_width);
        cJSON_AddNumberToObject(row, "height", s_viewport_height);
        cJSON_AddNumberToObject(row, "menu",
                                g_settings.vsh_menu_width * g_settings.vsh_menu_scale);
        break;
      }
      cJSON_AddStringToObject(row, "type", "toggle");
      cJSON_AddBoolToObject(row, "value", option.value == "1");
      break;
    case OptionType::SliderInt:
    case OptionType::SliderFloat: {
      const bool is_float = option.type == OptionType::SliderFloat;
      cJSON_AddStringToObject(row, "type", "slider");
      cJSON_AddNumberToObject(row, "value", SweetyNative::slider_number(option));
      cJSON_AddNumberToObject(row, "min", is_float ? option.minimum_f
                                                   : option.minimum_i);
      cJSON_AddNumberToObject(row, "max", is_float ? option.maximum_f
                                                   : option.maximum_i);
      cJSON_AddNumberToObject(row, "step", SweetyNative::slider_step(option));
      cJSON_AddBoolToObject(row, "float", is_float);
      cJSON_AddStringToObject(row, "text", option.value.c_str());
      break;
    }
    case OptionType::Strings: {
      cJSON_AddStringToObject(row, "type", "choice");
      cJSON_AddNumberToObject(row, "value", option.string_index);
      cJSON_AddNumberToObject(row, "count", option.string_count);
      cJSON_AddStringToObject(row, "text", option.value.c_str());
      cJSON *labels = cJSON_AddArrayToObject(row, "labels");
      for (const std::string &label :
           remote_choice_labels(request.page, index, option))
        cJSON_AddItemToArray(labels, cJSON_CreateString(label.c_str()));
      if (option.id == OptionId::CustomFontFile) /* labels are the file names */
        cJSON_AddStringToObject(row, "preview", "font");
      if (option.id == OptionId::ShellToggleStyle) {
        cJSON_AddStringToObject(row, "preview", "switch");
        cJSON_AddItemToObject(row, "styles",
                              AniketosTheme::ToggleStyles::PreviewJson());
      }
      break;
    }
    case OptionType::ColorSlider: {
      const std::string hex = remote_hex(color_of(option.id));
      cJSON_AddStringToObject(row, "type", "colour");
      cJSON_AddStringToObject(row, "value", hex.c_str());
      cJSON_AddStringToObject(row, "rgb", hex.c_str());
      break;
    }
    case OptionType::Action:
      cJSON_AddStringToObject(row, "type", "action");
      if (!option.value.empty())
        cJSON_AddStringToObject(row, "text", option.value.c_str());
      if (const char *input = remote_input(option.id)) {
        cJSON_AddStringToObject(row, "input", input);
        cJSON_AddStringToObject(row, "current",
                                remote_input_text(option).c_str());
      }
      break;
    case OptionType::Value:
      cJSON_AddStringToObject(row, "type", "value");
      cJSON_AddStringToObject(row, "value", option.value.c_str());
      cJSON_AddBoolToObject(row, "wide", option.wide_value);
      break;
    }
    switch (remote_flag(option)) {
    case RemoteRowFlag::Danger:
      cJSON_AddStringToObject(row, "danger", "confirm");
      break;
    case RemoteRowFlag::Disconnects:
      cJSON_AddStringToObject(row, "danger", "confirm");
      cJSON_AddBoolToObject(row, "disconnects", true);
      break;
    case RemoteRowFlag::Reveal: /* on screen: IP, MAC, name, serial */
      cJSON_AddStringToObject(row, "danger", "reveal");
      break;
    case RemoteRowFlag::Identity:
      cJSON_AddBoolToObject(row, "identity", true);
      break;
    case RemoteRowFlag::Trusted:
      cJSON_AddBoolToObject(row, "trusted", true);
      break;
    case RemoteRowFlag::None:
      break;
    }
    cJSON_AddItemToArray(rows, row);
  }
  return onion_cjson::print_owned(out);
}

void *remote_power_later(void *arg) {
  usleep(500 * 1000); /* the reply is on its way first */
  bool failed = false;
  switch (static_cast<RemotePowerAction>(reinterpret_cast<intptr_t>(arg))) {
  case RemotePowerAction::Rest:
    failed = sceApplicationSystemSuspend() != 0;
    break;
  case RemotePowerAction::Reboot:
    failed = sceSystemServiceRequestReboot() != 0;
    break;
  case RemotePowerAction::PowerOff:
    failed = sceSystemServiceRequestPowerOff() != 0;
    break;
  case RemotePowerAction::RestartUi:
    failed = !IPC_Client::getInstance(false).RestartShellUI();
    break;
  case RemotePowerAction::Unload:
    IPC_Client::getInstance(false).ShutdownStack();
    break;
  }
  if (failed)
    notify("notify.vsh.power.failed");
  return nullptr;
}

bool remote_power_action(OptionId id, RemotePowerAction &out) {
  switch (id) {
  case OptionId::RestMode: out = RemotePowerAction::Rest; return true;
  case OptionId::RebootConsole: out = RemotePowerAction::Reboot; return true;
  case OptionId::PowerOff: out = RemotePowerAction::PowerOff; return true;
  case OptionId::RestartShell: out = RemotePowerAction::RestartUi; return true;
  case OptionId::UnloadStack: out = RemotePowerAction::Unload; return true;
  default: return false;
  }
}

/* "x,y": where the menu stands, as the stick leaves it (move_menu_with_stick). */
bool remote_move_menu(const std::string &value, std::string &error) {
  float x = 0.0f, y = 0.0f;
  char tail = 0;
  if (std::sscanf(value.c_str(), "%f,%f%c", &x, &y, &tail) != 2 ||
      !std::isfinite(x) || !std::isfinite(y)) {
    error = "bad_request";
    return false;
  }
  g_settings.vsh_menu_x = x;
  g_settings.vsh_menu_y = y;
  clamp_menu_position();
  request_save();
  return true;
}

/* One change to a row through the TV's own code. False + reason otherwise. */
bool remote_change(const Option &option, const RemoteChange &change,
                   std::string &error) {
  if (option.id == OptionId::MenuMove)
    return remote_move_menu(change.value, error);
  switch (option.type) {
  case OptionType::Toggle: {
    const bool wanted = change.value == "1" || change.value == "true";
    if (!wanted && change.value != "0" && change.value != "false") {
      error = "bad_request";
      return false;
    }
    if ((option.value == "1") == wanted)
      return true;
    /* the web warned and the session is trusted: no TV alert, which would
       also hide and re-open the menu (ask_reveal) */
    if (option.id == OptionId::DevkitOverlayInfo && wanted) {
      flip_toggle(option.id);
      request_save();
      return true;
    }
    activate(option);
    return true;
  }
  case OptionType::SliderInt:
  case OptionType::SliderFloat: {
    char *end = nullptr;
    const float wanted = std::strtof(change.value.c_str(), &end);
    if (change.value.empty() || *end || !std::isfinite(wanted)) {
      error = "bad_request";
      return false;
    }
    const float step = SweetyNative::slider_step(option);
    int steps = static_cast<int>(
        std::lround((wanted - SweetyNative::slider_number(option)) / step));
    steps = std::clamp(steps, -400, 400);
    for (; steps > 0; --steps)
      change_option(option, 1);
    for (; steps < 0; ++steps)
      change_option(option, -1);
    return true;
  }
  case OptionType::Strings: {
    char *end = nullptr;
    const long wanted = std::strtol(change.value.c_str(), &end, 10);
    if (change.value.empty() || *end || wanted < 0 ||
        wanted >= option.string_count) {
      error = "bad_request";
      return false;
    }
    int steps = static_cast<int>(wanted) - selector_index_for(option.id);
    if (steps == 0)
      return true;
    switch (option.id) {
    case OptionId::HomeVideoFile:
    case OptionId::HomeImageFile:
    case OptionId::AccountAvatarFile:
    case OptionId::CustomFontFile:
      change_option(option, steps); /* one jump: one restart of the video */
      return true;
    default:
      break;
    }
    for (; steps > 0; --steps)
      change_option(option, 1);
    for (; steps < 0; ++steps)
      change_option(option, -1);
    return true;
  }
  case OptionType::ColorSlider: {
    AniketosTheme::RGB rgb{};
    if (!parse_remote_hex(change.value, rgb)) {
      error = "bad_request";
      return false;
    }
    write_color(option.id, rgb);
    finish_change(option.id);
    return true;
  }
  case OptionType::Action: {
    /* never the TV's prompt: {action:true} is an empty text (the default) */
    if (remote_input(option.id) || option.id == OptionId::HomeTabDelete)
      return remote_home_tab(option, change.value, error);
    if (!change.action) {
      error = "bad_request";
      return false;
    }
    RemotePowerAction power{};
    if (remote_power_action(option.id, power))
      return RemotePower(power, error);
    /* the web asked already: the TV's "press again" is answered here */
    const OptionId armed = s_armed_option;
    s_armed_option = option.id;
    activate(option);
    if (armed != option.id)
      s_armed_option = armed;
    return true;
  }
  case OptionType::Submenu:
  case OptionType::Value:
    break;
  }
  error = "not_actionable";
  return false;
}

} // namespace

bool RemotePage(const std::string &page, std::string &json,
                std::string &error) {
  RemotePageRequest request;
  if (!parse_remote_page(page, request)) {
    error = "not_found";
    return false;
  }
  RemoteView view(request);
  json = remote_page_json(page.empty() ? "root" : page, request);
  return true;
}

bool RemoteApply(const RemoteChange &change, std::string &json,
                 std::string &error) {
  RemotePageRequest request;
  if (!parse_remote_page(change.page, request)) {
    error = "not_found";
    return false;
  }
  /* not while the TV moves the menu or asks something */
  if (page_transition_active() || s_moving || s_confirming != OptionId::None) {
    error = "retry";
    return false;
  }
  /* in a game the menu has no Home behind it: untested, so read-only */
  if (s_game_session) {
    error = "in_game";
    return false;
  }
  {
    RemoteView view(request);
    const std::vector<Option> options = build_page(request.page);
    const Option *option = nullptr;
    for (const Option &candidate : options)
      if (candidate.type != OptionType::Submenu &&
          candidate.type != OptionType::Value &&
          remote_row_key(candidate) == change.row) {
        option = &candidate;
        break;
      }
    if (!option) {
      error = "row_gone";
      return false;
    }
    const RemoteRowFlag flag = remote_flag(*option);
    if (flag == RemoteRowFlag::Identity) { /* GET /console/identity instead */
      error = "console_only";
      return false;
    }
    if (flag != RemoteRowFlag::None && !change.trusted) {
      error = "approval_required";
      return false;
    }
    LOG_INFO("[ANIVSH:REMOTE] page=%s row='%s' value='%s'",
             remote_page_name(request.page), option->title.c_str(),
             change.value.c_str());
    if (!remote_change(*option, change, error))
      return false;
  }
  ++s_remote_rev;
  s_dirty = true;
  /* Sweety's native rows only redraw on their own presses */
  if (SweetyNative::s_active && !s_stack.empty() &&
      s_stack.back().page == request.page)
    SweetyNative::open_page(static_cast<int>(s_stack.back().selected));
  return RemotePage(change.page, json, error);
}

bool RemoteAccountAvatar(const std::string &file, bool trusted,
                         std::string &error) {
  const auto row = [](OptionId id) {
    return std::to_string(static_cast<int>(id));
  };
  std::string json;
  if (!file.empty()) {
    const int index = index_of(AccountAvatar::Files(), file);
    if (index < 0) {
      error = "not_found";
      return false;
    }
    if (!RemoteApply({"home_profile", row(OptionId::AccountAvatarFile),
                      std::to_string(index), false, trusted},
                     json, error))
      return false;
  }
  return RemoteApply({"home_profile", row(OptionId::AccountAvatarEnabled),
                      file.empty() ? "0" : "1", false, trusted},
                     json, error);
}

bool RemoteRescan(const std::string &kind) {
  if (kind == "video")
    HomeVideo::Videos(true);
  else if (kind == "picture")
    HomeVideo::Images(true);
  else if (kind == "avatar")
    AccountAvatar::Files(true);
  else if (kind == "font")
    AniketosTheme::CustomFont::Files(true);
  else if (kind != "icon" && kind != "particle") /* read when they are drawn */
    return false;
  ++s_remote_rev;
  return true;
}

bool RemotePower(RemotePowerAction action, std::string &error) {
  if ((action == RemotePowerAction::RestartUi &&
       !AniketosRuntime::service_available(false, "shell-restart")) ||
      (action == RemotePowerAction::Unload &&
       !AniketosRuntime::service_available(false, "stack-shutdown"))) {
    error = "unavailable";
    return false;
  }
  (void)flush_save();
  Hide();
  pthread_t thread;
  if (pthread_create(&thread, nullptr, remote_power_later,
                     reinterpret_cast<void *>(static_cast<intptr_t>(action))) !=
      0) {
    error = "unavailable";
    return false;
  }
  pthread_detach(thread);
  LOG_INFO("[ANIVSH:REMOTE] power action %d", static_cast<int>(action));
  return true;
}
