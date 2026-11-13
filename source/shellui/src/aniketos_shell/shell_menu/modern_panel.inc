/* Modern Aniketos: the Shell Menu as a tall card (modern_layout.hpp) drawn
 * with the Kabuki kit's PUI backend.
 *
 * The header's tabs are "Now" and the top page's areas; an area's pages,
 * options and actions are the menu's own (build_page, activate,
 * change_option), turned into rows by Sweety's adapter (row_of, page_icon).
 * "Now" shows the running game, a payload being installed, the payload
 * updates and Power. The quick tiles at the bottom open the Toolbox, the
 * Payload Center and its search, restart the interface and open the cheats.
 * When the kit cannot draw (anything missing at run time) the menu goes back
 * to Akari.
 *
 * Input: Left/Right on the tabs open the areas, L1/R1 switch them from
 * anywhere, Up from the first row reaches the tabs, Down past the last row
 * the quick tiles, Cross acts, Circle goes back, then closes.
 */
namespace ModernPanel {
namespace Kit = AniketosUI::Kit;
namespace Center = ::onion::shellui::payload_center;

constexpr const char *kPanelName = "id_anivsh_modern";
constexpr const char *kChevron = " \xE2\x80\xBA "; /* " › " */

bool s_open = false;
/* The kit could not draw once: Akari until the next start. */
bool s_failed = false;
/* Never destroyed with the module: their destructors talk to Mono. */
Kit::PuiBackend *s_kit = nullptr;
Modern::Layout *s_layout = nullptr;
Modern::Look s_look{};
uint32_t s_parent_handle = 0;
Modern::View s_view{};
bool s_view_dirty = true;
uint64_t s_view_ms = 0;
/* the open tab (0: Now, n: the top page's area n - 1), where the focus is,
   and the focus on the Now tab and on the quick tiles */
int s_tab = 0;
int s_zone = Modern::kBody;
size_t s_now_at = 0;
int s_quick_at = 0;
/* frames left to measure the brand line as the console laid it out */
int s_brand_tries = 0;

enum class NowItem { Center, Cheats, Game, Progress, Updates, Power };
enum class QuickItem { Toolbox, Payloads, Search, RestartUi, Cheats };
constexpr QuickItem kQuick[] = {QuickItem::Toolbox, QuickItem::Payloads,
                                QuickItem::Search, QuickItem::RestartUi,
                                QuickItem::Cheats};

/* What the Now tab shows, read when the view is made. */
struct NowData {
  bool game = false;
  std::string game_id, game_name, game_picture;
  bool busy = false;
  std::string busy_item, busy_phase;
  int busy_percent = -1;
  int updates = 0;
};
NowData s_now{};

void read_now() {
  NowData now;
  int app_id = -1;
  now.game = Get_Running_App_TID(now.game_id, app_id) &&
             TitleInfo::Valid(now.game_id);
  if (now.game) {
    static std::string named_id, name; /* param.json read once per game */
    if (named_id != now.game_id) {
      named_id = now.game_id;
      name = TitleInfo::ReadName(now.game_id);
    }
    now.game_name = name.empty() ? now.game_id : name;
    const std::string picture = "/user/appmeta/" + now.game_id + "/icon0.png";
    if (access(picture.c_str(), R_OK) == 0)
      now.game_picture = picture;
  }
  now.busy = payload_progress_running(now.busy_item, now.busy_phase,
                                      now.busy_percent);
  now.updates = Center::updates_available();
  s_now = std::move(now);
}

std::string count_badge(int n) {
  return n <= 0 ? std::string() : n > 9 ? std::string("9+") : std::to_string(n);
}

/* The Now tab's rows, then its tiles. */
std::vector<NowItem> now_items(size_t *rows = nullptr) {
  std::vector<NowItem> items = {NowItem::Center};
  if (s_now.game)
    items.push_back(NowItem::Cheats);
  if (rows)
    *rows = items.size();
  if (s_now.game)
    items.push_back(NowItem::Game);
  if (s_now.busy)
    items.push_back(NowItem::Progress);
  if (s_now.updates > 0)
    items.push_back(NowItem::Updates);
  items.push_back(NowItem::Power);
  return items;
}

const char *quick_icon(QuickItem item) {
  switch (item) {
  case QuickItem::Toolbox: return "iconid_build";
  case QuickItem::Payloads: return "iconid_application";
  case QuickItem::Search: return "iconid_search";
  case QuickItem::RestartUi: return "iconid_update";
  case QuickItem::Cheats: return "iconid_game_assists";
  }
  return "iconid_option";
}

Modern::Look current_look() {
  return {light_menu_appearance(), g_settings.vsh_menu_scale, 1.0f,
          AniketosTheme::CustomFont::Generation()};
}

bool Wanted() {
  return active_menu_theme() == kThemeModern && !s_failed && s_host;
}

/* The stack as this style reads it: the top page, then the open area's page
   (tab > 0), then what was entered from there. */
void settle(const std::vector<Option> &main) {
  if (s_stack.empty() || s_stack.front().page != Page::Main)
    s_stack.assign(1, PageState{});
  s_tab = std::clamp(s_tab, 0, static_cast<int>(main.size()));
  if (s_tab == 0)
    return;
  const Page area = main[static_cast<size_t>(s_tab - 1)].target;
  s_stack.front().selected = static_cast<size_t>(s_tab - 1);
  if (s_stack.size() < 2 || s_stack[1].page != area) {
    s_stack.resize(1);
    PageState next{};
    next.page = area;
    s_stack.push_back(next);
  }
}

bool on_now() { return s_stack.size() == 1; }

size_t body_count() {
  return on_now() ? now_items().size() : build_page(s_stack.back().page).size();
}

void teardown(bool managed = true) {
  if (managed) {
    if (s_kit)
      s_kit->Detach();
    if (s_host)
      remove_named(s_host, kPanelName);
  } else if (s_kit) {
    s_kit->Abandon();
  }
  delete s_kit;
  s_kit = nullptr;
  delete s_layout;
  s_layout = nullptr;
  if (s_parent_handle)
    mono_gchandle_free(s_parent_handle);
  s_parent_handle = 0;
}

bool build() {
  if (!s_host || !mono_gchandle_new)
    return false;
  remove_named(s_host, kPanelName);
  MonoObject *panel = create_panel(s_host, kPanelName);
  if (!panel)
    return false;
  s_parent_handle = mono_gchandle_new(panel, 0);
  panel_geometry(panel, 0.0f, 0.0f, s_viewport_width, s_viewport_height);
  panel_hide(panel); /* a container: no background of its own */
  s_kit = new Kit::PuiBackend();
  s_layout = new Modern::Layout();
  s_look = current_look();
  if (!s_kit->Attach(panel, nullptr) || !s_layout->Create(*s_kit, s_look)) {
    LOG_ERROR("[ANIVSH:MODERN] the panel could not be made; Akari instead");
    teardown();
    return false;
  }
  s_brand_tries = 30;
  return true;
}

/* The kit failed while drawing: Akari takes over. */
void fail() {
  LOG_ERROR("[ANIVSH:MODERN] the panel stopped drawing; Akari instead");
  const bool was_open = s_open;
  s_open = false;
  s_failed = true;
  teardown();
  if (was_open)
    ShellMenu::Show();
}

void play(Kit::Sound sound) {
  if (s_kit)
    s_kit->Play(sound);
}

Sweety::Row page_row(const char *title, const char *icon) {
  Sweety::Row row;
  row.kind = Sweety::RowKind::Page;
  row.title = title;
  row.icon = Kit::Icon(icon);
  return row;
}

Modern::Tile tile(std::string title, std::string detail, const char *icon,
                  Kit::Rgb colour) {
  Modern::Tile t;
  t.title = std::move(title);
  t.detail = std::move(detail);
  t.icon = Kit::Icon(icon);
  t.colour = colour;
  return t;
}

void now_view(Modern::View &view) {
  size_t rows = 0;
  const std::vector<NowItem> items = now_items(&rows);
  for (size_t i = 0; i < items.size(); ++i) {
    switch (items[i]) {
    case NowItem::Center:
      view.rows.push_back(page_row(tr("payload_center.link"), "iconid_application"));
      break;
    case NowItem::Cheats:
      view.rows.push_back(page_row(tr("cheats.link"), "iconid_game_assists"));
      break;
    case NowItem::Game: {
      Modern::Tile t = tile(s_now.game_name,
                            std::string(tr("payload_center.running")) + "  " + s_now.game_id,
                            "iconid_game", {40 / 255.f, 60 / 255.f, 110 / 255.f});
      t.picture = s_now.game_picture;
      view.tiles.push_back(t);
      break;
    }
    case NowItem::Progress: {
      Modern::Tile t = tile(s_now.busy_item.empty() ? tr("payload_center.link")
                                                    : s_now.busy_item,
                            s_now.busy_phase, "iconid_download",
                            {30 / 255.f, 30 / 255.f, 34 / 255.f});
      t.progress = s_now.busy_percent >= 0 ? s_now.busy_percent / 100.0f : 0.0f;
      if (s_now.busy_percent >= 0)
        t.percent = std::to_string(s_now.busy_percent) + "%";
      view.tiles.push_back(t);
      break;
    }
    case NowItem::Updates: {
      Modern::Tile t = tile(tr("vsh.modern.updates"),
                            toolbox_i18n::format("vsh.modern.updates_fmt", s_now.updates),
                            "iconid_system_update", {24 / 255.f, 96 / 255.f, 72 / 255.f});
      t.badge = count_badge(s_now.updates);
      view.tiles.push_back(t);
      break;
    }
    case NowItem::Power:
      view.tiles.push_back(tile(tr("vsh.m.power"), tr("vsh.modern.power_sub"),
                                "iconid_power", {58 / 255.f, 58 / 255.f, 64 / 255.f}));
      break;
    }
  }
  s_now_at = std::min(s_now_at, items.size() - 1);
  view.at = static_cast<int>(s_now_at);
}

void make_view() {
  read_now();
  const std::vector<Option> main = build_page(Page::Main);
  settle(main);
  Modern::View view;
  const std::string updates = count_badge(s_now.updates);
  view.tabs.push_back({Kit::Icon("iconid_quick_menu"), updates});
  for (const Option &option : main)
    view.tabs.push_back({Kit::Icon(SweetyPanel::page_icon(option.target)),
                         option.target == Page::Settings ? updates : std::string()});
  view.tab = s_tab;
  view.title = s_tab == 0 ? tr("vsh.modern.now")
                          : page_title(main[static_cast<size_t>(s_tab - 1)].target);
  for (size_t i = s_tab > 0 ? 2 : 1; i < s_stack.size(); ++i)
    view.title += std::string(kChevron) + page_title(s_stack[i].page);
  if (on_now()) {
    now_view(view);
  } else {
    PageState &state = s_stack.back();
    const std::vector<Option> options = build_page(state.page);
    ensure_selection(state, options);
    for (const Option &option : options)
      view.rows.push_back(SweetyPanel::row_of(option));
    view.at = static_cast<int>(state.selected);
  }
  if (s_zone == Modern::kBody && view.rows.empty() && view.tiles.empty())
    s_zone = Modern::kHeader;
  view.zone = s_zone;
  if (s_zone == Modern::kHeader)
    view.at = s_tab;
  for (QuickItem item : kQuick)
    view.quick.push_back({Kit::Icon(quick_icon(item)),
                          item == QuickItem::Payloads ? updates : std::string()});
  if (s_zone == Modern::kBottom)
    view.at = s_quick_at;
  const Color accent = right_color(1.0f);
  view.accent = {accent.r, accent.g, accent.b};
  /* the menu's position is in the host's pixels; the layout's in 1080p units */
  view.x = g_settings.vsh_menu_x * kReferenceWidth / s_viewport_width;
  view.y = g_settings.vsh_menu_y * kReferenceHeight / s_viewport_height;
  s_view = std::move(view);
}

bool Show() {
  if (!Wanted())
    return false;
  if (s_open)
    return true;
  const std::vector<Option> main = build_page(Page::Main);
  if (!SweetyPanel::rail_for(main)) { /* the tabs need a top page of areas */
    s_failed = true;
    return false;
  }
  if (s_save_pending)
    (void)flush_save();
  (void)LoadSettings();
  if (s_stack.empty())
    s_stack.push_back(PageState{});
  /* the area another style (or this one) left open is the open tab */
  s_tab = 0;
  for (size_t i = 0; s_stack.size() >= 2 && i < main.size(); ++i)
    if (main[i].target == s_stack[1].page)
      s_tab = static_cast<int>(i) + 1;
  reset_page_selection(s_stack.back());
  Center::reload(false);
  if (!s_kit && !build()) {
    s_failed = true;
    return false;
  }
  s_open = true;
  s_view_dirty = true;
  s_zone = Modern::kBody;
  s_now_at = 0;
  play(Kit::Sound::OpenPanel);
  LOG_INFO("[ANIVSH:MODERN] panel opened tab=%d page=%s", s_tab,
           page_title(s_stack.back().page));
  return true;
}

void Hide() {
  if (!s_open)
    return;
  s_open = false;
  play(Kit::Sound::ClosePanel);
  s_armed_option = OptionId::None;
  request_save();
}

/* The host is going: nothing of the panel may outlive it. */
void Release(bool managed) {
  s_open = false;
  teardown(managed);
}

void back() {
  s_armed_option = OptionId::None;
  if (s_stack.size() > (s_tab > 0 ? 2u : 1u)) {
    s_stack.pop_back();
    s_zone = Modern::kBody;
    play(Kit::Sound::Cancel);
  } else {
    ShellMenu::Hide();
  }
}

/* Closes the menu and opens the Toolbox, then `resource` on it ("" the
   Toolbox's own first page). */
void open_toolbox(const char *resource, bool search = false) {
  play(Kit::Sound::Decide);
  ShellMenu::Hide();
  if (resource[0])
    Center::request_open_page(resource, search);
  if (!shellui_open_toolbox()) {
    LOG_WARN("[ANIVSH:MODERN] the Toolbox could not be opened");
    notify("notify.payload_center.navigation_failed");
  }
}

void switch_tab(int direction, const std::vector<Option> &main) {
  const int next = std::clamp(s_tab + direction, 0, static_cast<int>(main.size()));
  if (next == s_tab)
    return;
  s_tab = next;
  s_armed_option = OptionId::None;
  s_stack.resize(1);
  s_now_at = 0;
  settle(main);
  play(Kit::Sound::FocusMove);
  if (s_zone == Modern::kBody && body_count() == 0)
    s_zone = Modern::kHeader;
}

void press_now(NowItem item) {
  switch (item) {
  case NowItem::Center:
  case NowItem::Progress:
  case NowItem::Updates:
    open_toolbox("pldc_center.xml");
    return;
  case NowItem::Cheats:
  case NowItem::Game:
    open_toolbox("cheats.xml");
    return;
  case NowItem::Power: {
    PageState next{};
    next.page = Page::Power;
    s_stack.push_back(next);
    play(Kit::Sound::Decide);
    return;
  }
  }
}

void press_quick(QuickItem item) {
  switch (item) {
  case QuickItem::Toolbox:
    open_toolbox("");
    return;
  case QuickItem::Payloads:
    open_toolbox("pldc_center.xml");
    return;
  case QuickItem::Search:
    open_toolbox("pldc_center.xml", true);
    return;
  case QuickItem::Cheats:
    open_toolbox("cheats.xml");
    return;
  case QuickItem::RestartUi: {
    const Option restart = action(tr("vsh.m.restart_ui"), OptionId::RestartShell);
    if (!confirmed(restart)) /* a second press restarts */
      return;
    play(Kit::Sound::Decide);
    activate(restart);
    return;
  }
  }
}

void press(const Option &option) {
  switch (option.type) {
  case OptionType::Submenu:
    SweetyPanel::enter(option);
    play(Kit::Sound::Decide);
    return;
  case OptionType::Value:
    return;
  case OptionType::Toggle:
    /* the sound first: the action may close the menu (a confirmation) */
    play(option.value == "1" ? Kit::Sound::SwitchOff : Kit::Sound::SwitchOn);
    activate(option);
    return;
  default:
    play(Kit::Sound::Decide);
    activate(option);
    return;
  }
}

void to_body(bool last) {
  const size_t count = body_count();
  if (!count) {
    s_zone = last ? Modern::kHeader : Modern::kBottom;
    return;
  }
  s_zone = Modern::kBody;
  if (on_now()) {
    s_now_at = last ? count - 1 : 0;
  } else {
    PageState &state = s_stack.back();
    const std::vector<Option> options = build_page(state.page);
    ensure_selection(state, options);
    commit_selection(state, options, last ? options.size() - 1 : 0);
  }
}

void HandleInput(uint32_t down) {
  if (!s_open)
    return;
  s_view_dirty = true;
  const std::vector<Option> main = build_page(Page::Main);
  settle(main);
  const int zone = s_zone;
  if (down & (L1 | R1)) {
    switch_tab((down & L1) ? -1 : 1, main);
    return;
  }
  if (zone == Modern::kHeader) {
    if (down & (Left | Right))
      switch_tab((down & Left) ? -1 : 1, main);
    else if (down & (Down | Cross)) {
      to_body(false);
      play(Kit::Sound::FocusMove);
    } else if (down & Circle)
      back();
    return;
  }
  if (zone == Modern::kBottom) {
    const int count = static_cast<int>(std::size(kQuick));
    const int before = s_quick_at;
    if (down & Left)
      s_quick_at = std::max(0, s_quick_at - 1);
    if (down & Right)
      s_quick_at = std::min(count - 1, s_quick_at + 1);
    if (s_quick_at != before) {
      s_armed_option = OptionId::None;
      play(Kit::Sound::FocusMove);
    }
    if (down & Up) {
      s_armed_option = OptionId::None;
      to_body(true);
      play(Kit::Sound::FocusMove);
    } else if (down & Cross) {
      press_quick(kQuick[s_quick_at]);
    } else if (down & Circle) {
      back();
    }
    return;
  }
  if (on_now()) {
    const std::vector<NowItem> items = now_items();
    s_now_at = std::min(s_now_at, items.size() - 1);
    if (down & Up) {
      if (s_now_at > 0)
        --s_now_at;
      else
        s_zone = Modern::kHeader;
      play(Kit::Sound::FocusMove);
    } else if (down & Down) {
      if (s_now_at + 1 < items.size())
        ++s_now_at;
      else
        s_zone = Modern::kBottom;
      play(Kit::Sound::FocusMove);
    } else if (down & Cross) {
      press_now(items[s_now_at]);
    } else if (down & Circle) {
      back();
    }
    return;
  }
  PageState &state = s_stack.back();
  const std::vector<Option> options = build_page(state.page);
  ensure_selection(state, options);
  if (options.empty()) {
    if (down & Up)
      s_zone = Modern::kHeader;
    else if (down & Down)
      s_zone = Modern::kBottom;
    else if (down & Circle)
      back();
    return;
  }
  const size_t before = state.selected;
  if (down & Up) {
    if (state.selected > 0)
      commit_selection(state, options, state.selected - 1);
    else
      s_zone = Modern::kHeader;
    play(Kit::Sound::FocusMove);
  } else if (down & Down) {
    if (state.selected + 1 < options.size())
      commit_selection(state, options, state.selected + 1);
    else
      s_zone = Modern::kBottom;
    play(Kit::Sound::FocusMove);
  }
  if (state.selected != before || s_zone != zone) {
    s_armed_option = OptionId::None;
    return;
  }
  /* a copy: what follows can change the page stack */
  const Option selected = options[state.selected];
  const bool slider = selected.type == OptionType::SliderInt ||
                      selected.type == OptionType::SliderFloat ||
                      selected.type == OptionType::ColorSlider;
  if ((slider || selected.type == OptionType::Strings) && (down & (Left | Right))) {
    play(slider ? Kit::Sound::Slider : Kit::Sound::FocusMove);
    change_option(selected, (down & Left) ? -1 : 1);
  }
  if (down & Cross)
    press(selected);
  /* Square: a colour row moves the hue, the brightness or the saturation */
  if ((down & Square) && selected.type == OptionType::ColorSlider) {
    ColorMode &mode = color_mode(selected.id);
    mode = static_cast<ColorMode>((static_cast<int>(mode) + 1) %
                                  static_cast<int>(ColorMode::Count));
    play(Kit::Sound::Decide);
  }
  if (down & Circle)
    back();
}

/* The brand line where the console laid out its name (Apparition measures
   its title the same way); the kit's estimate until then. */
void measure_brand() {
  if (s_brand_tries <= 0)
    return;
  --s_brand_tries;
  const float pixels = exact_label_text_width(
      s_kit->Managed(s_layout->BrandLabel()), 0.0f);
  if (pixels <= 0.0f || s_viewport_width <= 0.0f)
    return;
  s_brand_tries = 0;
  const float units = pixels * kReferenceWidth / s_viewport_width / s_layout->Scale();
  s_layout->Brand(*s_kit, units);
  LOG_INFO("[ANIVSH:MODERN] brand width %.1f units (estimate %.1f)", units,
           Kit::TextWidth("ANIKETOS", 27, Kit::kMedium));
}

void Tick() {
  if (!s_kit)
    return;
  /* the panel is made for one look: a new one (light, scale, font) is made
     again, in place */
  if (!Modern::SameLook(current_look(), s_look)) {
    teardown();
    if (!build()) {
      fail();
      return;
    }
    s_view_dirty = true;
  }
  measure_brand();
  const uint64_t now = MonotonicMs();
  /* readings and an install's progress show within a quarter second,
     settings changed elsewhere (the website, Toolbox) within a second */
  const bool live = !s_stack.empty() &&
                    (s_stack.back().page == Page::Fan ||
                     s_stack.back().page == Page::Information ||
                     (on_now() && s_now.busy));
  if (s_open && !s_stack.empty() &&
      (s_view_dirty || now - s_view_ms >= (live ? 250u : 1000u))) {
    make_view();
    s_view_dirty = false;
    s_view_ms = now;
  } else {
    const Color accent = right_color(1.0f); /* the colour animates per frame */
    s_view.accent = {accent.r, accent.g, accent.b};
  }
  s_layout->Frame(*s_kit, s_view, s_open, now * 1000);
  if (!s_kit->Ok()) {
    fail();
    return;
  }
  if (!s_open && s_layout->Closed())
    teardown();
}

} // namespace ModernPanel

/* for the pages (pages.inc), which come before this file */
namespace {
bool modern_panel_wanted() { return ModernPanel::Wanted(); }
} // namespace
