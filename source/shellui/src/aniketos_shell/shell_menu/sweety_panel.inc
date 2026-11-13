/* Sweety: the Shell Menu as a Kabuki-style panel (sweety_layout.hpp), drawn
 * with the Kabuki kit's PUI backend.
 *
 * The pages, options and actions are the menu's own (build_page, activate,
 * change_option); this side turns a page into the layout's rows, takes the
 * controller and plays the console's sounds. The top page's areas are an icon
 * rail beside the card. When the kit cannot draw (anything missing at run
 * time), the menu goes back to the PUI pop-up (sweety_native.inc), then to
 * Akari.
 *
 * Layout ported from Kabuki (https://github.com/stupiditytries/kabuki-ps5),
 * Copyright (C) stupiditytries, GPL-3.0-or-later.
 */
namespace SweetyPanel {
namespace Kit = AniketosUI::Kit;

constexpr const char *kPanelName = "id_anivsh_sweety";
/* the top page shows as a rail while it is only links, and not too many */
constexpr size_t kRailMost = 11;

bool s_open = false;
/* The kit could not draw once: the old Sweety until the next start. */
bool s_failed = false;
/* Never destroyed with the module: their destructors talk to Mono. */
Kit::PuiBackend *s_kit = nullptr;
Sweety::Layout *s_layout = nullptr;
Sweety::Look s_look{};
uint32_t s_parent_handle = 0;
Sweety::View s_view{};
bool s_view_dirty = true;
uint64_t s_view_ms = 0;
int s_presses = 0;
/* The area page last left for the rail, with its row: entered again from
   the rail, it comes back as it was. */
PageState s_area{};
bool s_area_kept = false;

/* A system icon for each page (the rail, headers and links). */
const char *page_icon(Page page) {
  switch (page) {
  case Page::Main: return "iconid_ps5";
  case Page::ConsoleManagement: return "iconid_ps5";
  case Page::Information: return "iconid_information";
  case Page::HiddenApps: return "iconid_games_and_apps";
  case Page::Power: return "iconid_power";
  case Page::Fan: return "iconid_performance_advanced";
  case Page::PowerIndicator: return "iconid_power_options";
  case Page::Buzzer: return "iconid_notification";
  case Page::Controller: return "iconid_ps5_wireless_controller";
  case Page::ControllerAnimations: return "iconid_color_correction";
  case Page::ControllerVibration: return "iconid_immersion";
  case Page::ControllerLeds: return "iconid_game_controller_1";
  case Page::HomeScreen: return "iconid_home";
  case Page::HomeVideo:
  case Page::HomeBgVideo: return "iconid_image_and_video";
  case Page::HomeBgImage: return "iconid_photo";
  case Page::HomeBgEffects: return "iconid_av_transition_effect";
  case Page::HomeParticles: return "iconid_celebrate";
  case Page::ShellClock: return "iconid_date_time";
  case Page::HomeTabs:
  case Page::HomeTabDetail: return "iconid_list";
  case Page::ShellTiles: return "iconid_grid";
  case Page::HomeProfile: return "iconid_person";
  case Page::Themes: return "iconid_customize_menu"; /* Themes */
  case Page::SystemCustomize: return "iconid_contrast";
  case Page::GlobalCustomization:
  case Page::Colors: return "iconid_color_correction";
  case Page::ShellBackground: return "iconid_photo";
  case Page::ShellOutline: return "iconid_av_crop";
  case Page::ShellUIPanels: return "iconid_control_center";
  case Page::IconColor: return "iconid_color_invert";
  case Page::OSD:
  case Page::HomeScreenOSD:
  case Page::HomeScreenOSDSettings: return "iconid_overlay_display";
  case Page::PerformanceOSD: return "iconid_performance_advanced";
  case Page::Customize: return "iconid_customize_menu";
  case Page::ScalePosition: return "iconid_av_move_position";
  case Page::Keyboard: return "iconid_mouse_keyboard";
  case Page::Debug: return "iconid_build";
  case Page::Settings: return "iconid_settings";
  }
  return "iconid_option";
}

/* Everything the widgets are made with. Tick compares it every frame and
   makes the panel again, in place, when a setting changed it. */
Sweety::Look current_look() {
  constexpr int kWeights[] = {Kit::kLight, Kit::kNormal, Kit::kBold};
  return {light_menu_appearance(),
          g_settings.vsh_menu_scale,
          g_settings.vsh_menu_width,
          g_settings.vsh_text_size / 18.0f, /* 18: the setting's default */
          kWeights[std::clamp(g_settings.vsh_font_weight, 0, 2)],
          AniketosTheme::CustomFont::Generation(),
          AniketosTheme::ToggleStyles::Current()};
}

bool Wanted() {
  return active_menu_theme() == kThemeSweety && !s_failed && s_host;
}

/* `managed`: false when the host tree is already going (a game came in):
   the kit's widgets go with it and only our side is dropped. */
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

bool build(bool open_now) {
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
  s_layout = new Sweety::Layout();
  s_look = current_look();
  if (!s_kit->Attach(panel, nullptr) ||
      !s_layout->Create(*s_kit, s_look, open_now)) {
    LOG_ERROR("[ANIVSH:SWEETY] the panel could not be made; pop-up instead");
    teardown();
    return false;
  }
  return true;
}

/* The kit failed while drawing: the old Sweety (or Akari) takes over. */
void fail() {
  LOG_ERROR("[ANIVSH:SWEETY] the panel stopped drawing; pop-up instead");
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

bool rail_for(const std::vector<Option> &main) {
  return !main.empty() && main.size() <= kRailMost &&
         std::all_of(main.begin(), main.end(), [](const Option &option) {
           return option.type == OptionType::Submenu;
         });
}

/* On the top page with a rail, the rail has the focus. */
bool on_rail(const std::vector<Option> &main) {
  return s_stack.size() == 1 && s_stack.back().page == Page::Main &&
         rail_for(main);
}

Sweety::Row row_of(const Option &option) {
  using Sweety::RowKind;
  Sweety::Row row;
  row.title = option.title;
  row.value = option.value;
  row.wide = option.wide_value;
  switch (option.type) {
  case OptionType::Submenu:
    row.kind = RowKind::Page;
    row.icon = Kit::Icon(page_icon(option.target));
    break;
  case OptionType::Toggle:
    row.kind = RowKind::Toggle;
    row.on = option.value == "1";
    break;
  case OptionType::SliderInt:
  case OptionType::SliderFloat: {
    row.kind = RowKind::Slider;
    const float low = option.type == OptionType::SliderInt
                          ? static_cast<float>(option.minimum_i)
                          : option.minimum_f;
    const float high = option.type == OptionType::SliderInt
                           ? static_cast<float>(option.maximum_i)
                           : option.maximum_f;
    row.fraction = high > low ? (SweetyNative::slider_number(option) - low) /
                                    (high - low)
                              : 0.0f;
    break;
  }
  case OptionType::Strings:
    row.kind = RowKind::Choice;
    break;
  case OptionType::Value:
    row.kind = RowKind::Reading;
    row.fraction = Sweety::ReadingShare(option.value);
    break;
  case OptionType::ColorSlider: {
    row.kind = RowKind::Colour;
    const AniketosTheme::RGB colour = color_of(option.id);
    row.swatch = {colour.r, colour.g, colour.b};
    /* the line shows where the hue, brightness or saturation is */
    row.fraction = option.maximum_i > 0
                       ? static_cast<float>(std::atoi(option.value.c_str())) /
                             static_cast<float>(option.maximum_i)
                       : 0.0f;
    row.value.clear();
    break;
  }
  default:
    row.kind = RowKind::Action;
    break;
  }
  return row;
}

void make_view() {
  Sweety::View view;
  const std::vector<Option> main = build_page(Page::Main);
  const bool rail = rail_for(main);
  if (rail)
    for (const Option &option : main)
      view.rail.push_back(Kit::Icon(page_icon(option.target)));
  PageState &state = s_stack.back();
  Page page = state.page;
  std::vector<Option> options;
  if (on_rail(main)) {
    /* the focused area's page, shown beside the rail before it is entered */
    ensure_selection(state, main);
    page = main[state.selected].target;
    options = build_page(page);
    view.rail_focused = true;
    view.rail_at = static_cast<int>(state.selected);
  } else {
    options = build_page(page);
    ensure_selection(state, options);
    view.focus = options.empty() ? -1 : static_cast<int>(state.selected);
    if (rail && s_stack.size() > 1 && s_stack.front().page == Page::Main)
      view.rail_at = static_cast<int>(s_stack.front().selected);
  }
  view.title = page_title(page);
  view.icon = Kit::Icon(page_icon(page));
  view.depth = static_cast<int>(s_stack.size());
  /* an area beside the rail and the same area entered are one page: going
     in and out moves only the focus, no cross-fade */
  const bool area = on_rail(main) || (rail && s_stack.size() == 2);
  view.page = static_cast<uint32_t>(page) |
              static_cast<uint32_t>(area ? 2 : s_stack.size()) << 8 |
              (page == Page::HomeTabDetail
                   ? static_cast<uint32_t>(s_home_tab_detail.slot + 1) << 16
                   : 0u);
  for (const Option &option : options)
    view.rows.push_back(row_of(option));
  if (view.focus >= 0) /* (media) a file row's preview */
    view.media = SweetyMedia::Of(options[static_cast<size_t>(view.focus)]);
  view.sections[Sweety::kPages] = tr("vsh.sweety.sec_pages");
  view.sections[Sweety::kSettings] = tr("vsh.sweety.sec_settings");
  view.sections[Sweety::kActions] = tr("vsh.sweety.sec_actions");
  view.sections[Sweety::kReadings] = tr("vsh.common.status");
  const Color accent = right_color(1.0f);
  view.accent = {accent.r, accent.g, accent.b};
  /* the menu's position is in the host's pixels; the layout's in 1080p units */
  view.x = g_settings.vsh_menu_x * kReferenceWidth / s_viewport_width;
  view.y = g_settings.vsh_menu_y * kReferenceHeight / s_viewport_height;
  view.presses = s_presses;
  s_view = std::move(view);
}

bool Show() {
  if (!Wanted())
    return false;
  if (s_open)
    return true;
  if (s_save_pending)
    (void)flush_save();
  (void)LoadSettings();
  if (s_stack.empty())
    s_stack.push_back(PageState{});
  reset_page_selection(s_stack.back());
  if (!s_kit && !build(false)) {
    s_failed = true;
    return false;
  }
  s_open = true;
  s_view_dirty = true;
  play(Kit::Sound::OpenPanel);
  LOG_INFO("[ANIVSH:SWEETY] panel opened page=%s", page_title(s_stack.back().page));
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

void enter(const Option &option) {
  if (option.target == Page::HomeTabDetail)
    remember_tab_detail(option);
  PageState next{};
  next.page = option.target;
  s_stack.push_back(next);
  play(Kit::Sound::Decide);
}

void back() {
  s_armed_option = OptionId::None;
  if (s_stack.size() == 2 && rail_for(build_page(Page::Main))) {
    s_area = s_stack.back();
    s_area_kept = true;
  }
  if (s_stack.size() > 1) {
    s_stack.pop_back();
    play(Kit::Sound::Cancel);
  } else {
    ShellMenu::Hide();
  }
}

void press(const Option &option) {
  ++s_presses;
  switch (option.type) {
  case OptionType::Submenu:
    enter(option);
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

void HandleInput(uint32_t down) {
  if (!s_open || s_stack.empty())
    return;
  s_view_dirty = true;
  const std::vector<Option> main = build_page(Page::Main);
  PageState &state = s_stack.back();
  if (on_rail(main)) {
    ensure_selection(state, main);
    const size_t count = main.size();
    if (down & (Up | Down)) {
      const size_t step = (down & Up) ? count - 1 : 1;
      commit_selection(state, main, (state.selected + step) % count);
      play(Kit::Sound::FocusMove);
    }
    if (down & (Cross | Right)) {
      ++s_presses;
      if (s_area_kept && s_area.page == main[state.selected].target) {
        s_stack.push_back(s_area); /* the area that is open: only the focus moves */
        play(Kit::Sound::Decide);
      } else {
        enter(main[state.selected]);
      }
    } else if (down & Circle) {
      back();
    }
    return;
  }
  const std::vector<Option> options = build_page(state.page);
  ensure_selection(state, options);
  if (options.empty()) {
    if (down & (Circle | Left))
      back();
    return;
  }
  const size_t before = state.selected;
  if ((down & Up) && state.selected > 0)
    commit_selection(state, options, state.selected - 1);
  if ((down & Down) && state.selected + 1 < options.size())
    commit_selection(state, options, state.selected + 1);
  if (state.selected != before) {
    s_armed_option = OptionId::None;
    play(Kit::Sound::FocusMove);
  }
  /* a copy: what follows can change the page stack */
  const Option selected = options[state.selected];
  const bool slider = selected.type == OptionType::SliderInt ||
                      selected.type == OptionType::SliderFloat ||
                      selected.type == OptionType::ColorSlider;
  const bool adjustable = slider || selected.type == OptionType::Strings;
  if (adjustable && (down & (Left | Right))) {
    ++s_presses;
    play(slider ? Kit::Sound::Slider : Kit::Sound::FocusMove);
    change_option(selected, (down & Left) ? -1 : 1);
  } else if ((down & Left) && s_stack.size() == 2 && rail_for(main)) {
    back(); /* Left from an area's page: back to the rail, as in Kabuki */
    return;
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

void Tick() {
  if (!s_kit)
    return;
  /* the panel is made for one look: a new one (light, scale, width) is
     made again, in place */
  if (!Sweety::SameLook(current_look(), s_look)) {
    teardown();
    if (!build(s_open)) {
      fail();
      return;
    }
    s_view_dirty = true;
  }
  const uint64_t now = MonotonicMs();
  /* readings show within a quarter second, settings changed elsewhere
     (the website, Toolbox) within a second */
  const bool live = !s_stack.empty() && (s_stack.back().page == Page::Fan ||
                                         s_stack.back().page == Page::Information);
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

} // namespace SweetyPanel

/* for the pages (pages.inc), which come before this file */
namespace {
bool sweety_panel_wanted() { return SweetyPanel::Wanted(); }
} // namespace
