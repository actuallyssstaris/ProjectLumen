/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Themes: icons. Zhi's rough drawings of the top-bar and tab icons for the preview (BAR_ICONS, ICONS, TAB_ICON_SVG, PAD),
// his list of the PS5's system icon names (SYSTEM_ICONS), and the icon window for the *Icon fields (themes contract r2 7.3):
// the console's own pictures (GET /system/icons/{name}), the theme's uploaded .png icons, controller buttons.
import { h, icon, clear } from '../../../ui/dom.js';
import { openSheet } from '../../../ui/sheet.js';
import { segmented } from '../../../ui/kit.js';
import { toast, toastErr } from '../../../ui/toast.js';
import { t } from '../../../i18n.js';
import { enc } from '../../../api.js';
import { assetUrl, sendFile, safeName } from './common.js';

const SVG = {
  search: '<circle cx="21" cy="21" r="12"/><path d="M30 30l10 10"/>',
  settings: '<circle cx="24" cy="24" r="6"/><path d="M20.6 5h6.8l1.1 5.2 3.6 2.1 5-1.7 3.4 5.9-4 3.5v4.2l4 3.5-3.4 5.9-5-1.7-3.6 2.1-1.1 5.2h-6.8l-1.1-5.2-3.6-2.1-5 1.7-3.4-5.9 4-3.5v-4.2l-4-3.5 3.4-5.9 5 1.7 3.6-2.1z"/>',
  powerBtn: '<path d="M24 7v15"/><path d="M15 12a15 15 0 1 0 18 0"/>',
  trophyBtn: '<path d="M15 8h18v9a9 9 0 0 1-18 0z"/><path d="M15 11H8c0 6 3 9 8 9M33 11h7c0 6-3 9-8 9"/><path d="M24 26v8M16 40h16M19 34h10v6H19z"/>',
  padInfo: '<path d="M14 15h20c5 0 8 4 9 10l1 7c1 4-3 6-6 3l-4-4H14l-4 4c-3 3-7 1-6-3l1-7c1-6 4-10 9-10z"/><path d="M15 21v6M12 24h6"/><circle cx="32" cy="22" r="1.4"/><circle cx="35" cy="26" r="1.4"/>',
  game: '<path d="M14 17h20c5 0 8 4 9 10l1 6c1 4-3 6-6 3l-4-4H14l-4 4c-3 3-7 1-6-3l1-6c1-6 4-10 9-10z"/><path d="M15 23v6M12 26h6"/><circle cx="32" cy="24" r="1.4"/><circle cx="35" cy="28" r="1.4"/>',
  game_list: '<rect x="8" y="10" width="14" height="12" rx="2"/><rect x="26" y="10" width="14" height="12" rx="2"/><rect x="8" y="26" width="14" height="12" rx="2"/><rect x="26" y="26" width="14" height="12" rx="2"/>',
  music_and_video: '<rect x="6" y="10" width="36" height="28" rx="4"/><path d="M21 18v12l10-6z"/>',
  history: '<path d="M10 24a14 14 0 1 0 4-10"/><path d="M8 10v6h6"/><path d="M24 16v9l6 4"/>',
  favorite: '<path d="M24 8l4.7 9.6 10.6 1.5-7.7 7.5 1.8 10.5L24 32.1l-9.4 5 1.8-10.5-7.7-7.5 10.6-1.5z"/>',
  new: '<path d="M24 6l3 12 12 3-12 3-3 12-3-12-12-3 12-3z"/>',
  folder: '<path d="M6 14a3 3 0 0 1 3-3h9l4 4h17a3 3 0 0 1 3 3v17a3 3 0 0 1-3 3H9a3 3 0 0 1-3-3z"/>',
};
SVG.app_library_media = SVG.music_and_video;
// Zhi's PAD: controller buttons drawn as the PS5 does in its hints.
const PAD = { x: '<path d="M16 16l16 16M32 16L16 32"/>', circle: '<circle cx="24" cy="24" r="9"/>', square: '<rect x="15" y="15" width="18" height="18" rx="1"/>',
  triangle: '<path d="M24 13l11 19H13z"/>' };
export const PAD_NAMES = ['l1', 'r1', 'l2', 'r2', 'x', 'circle', 'square', 'triangle', 'options', 'create', 'ps'];
// the default system icon of each tab (Zhi's tabIconsHtml)
export const TAB_DEFAULT = { tabsGameIcon: 'game', tabsMediaIcon: 'music_and_video' }; // a custom tab has none: its name stays

const colourOk = (c) => (/^#[0-9a-f]{6}([0-9a-f]{2})?$/i.test(c || '') ? c : '#ffffff');
function svgSpan(paths, size, col, sw = 3.5) {
  const s = h('span', { class: 'zt-svg', style: { width: size + 'px', height: size + 'px', color: colourOk(col) } });
  s.innerHTML = `<svg viewBox="0 0 48 48" width="${size}" height="${size}" fill="none" stroke="currentColor" stroke-width="${sw}" stroke-linecap="round" stroke-linejoin="round">${paths}</svg>`;
  return s;
}
// A drawing by id (search, settings, powerBtn, trophyBtn, padInfo, game, ...), or null.
export const drawing = (id, size, col) => (SVG[id] ? svgSpan(SVG[id], size, col) : null);

// Zhi's padIcon: a controller button (x, circle, l1, options...), drawn round like the console's hints.
export function padIcon(id, size, col) {
  const c = colourOk(col);
  if (PAD[id]) return svgSpan('<circle cx="24" cy="24" r="21" stroke-width="2.6"/>' + PAD[id], size, c, 3);
  if (id === 'options' || id === 'create')
    return svgSpan('<rect x="9" y="5" width="30" height="38" rx="8" stroke-width="2.6"/>' + (id === 'options' ? '<path d="M17 18h14M17 24h14M17 30h14"/>' : '<path d="M24 14v20"/>'), size, c, 3);
  return h('span', { class: 'zt-pad', style: { minWidth: size + 'px', height: size + 'px', fontSize: Math.round(size * 0.42) + 'px', color: c, borderColor: c,
    borderWidth: Math.max(2, Math.round(size / 18)) + 'px' }, text: id === 'ps' ? 'PS' : String(id).toUpperCase() });
}

// What an *Icon value draws in the preview: an uploaded .png of the theme, a drawing, a system icon, else its name boxed.
export function iconValue(theme, value, size, col, fallback) {
  const v = String(value || '').trim();
  if (/\.png$/i.test(v)) return h('img', { class: 'zt-ivimg', src: assetUrl(theme, 'icons', v), alt: '', style: { width: size + 'px', height: size + 'px' } });
  if (!v) return fallback ? drawing(fallback, size, col) : null;
  if (PAD_NAMES.includes(v.toLowerCase())) return padIcon(v.toLowerCase(), size, col);
  const d = drawing(v, size, col);
  if (d) return d;
  if (/^[a-z0-9_]+$/.test(v)) {
    const img = h('img', { class: 'zt-ivimg', src: '/api/v1/system/icons/' + v, alt: '', style: { width: size + 'px', height: size + 'px' } });
    img.addEventListener('error', () => img.replaceWith(h('span', { class: 'zt-ivname', style: { width: size + 'px', height: size + 'px' }, text: v })), { once: true });
    return img;
  }
  return h('span', { class: 'zt-ivname', style: { width: size + 'px', height: size + 'px' }, text: v });
}

// Zhi's SYSTEM_ICONS: the icon names of the PS5's own icon set (the console answers the ones its firmware has).
export const SYSTEM_ICONS = (
  '2step_verification,3d_audio,3d_audio_off_status,3rd_party_applemusic,3rd_party_applemusic_white,3rd_party_bits,' +
  '3rd_party_discord,3rd_party_discord_white,3rd_party_ea,3rd_party_ea_locked,3rd_party_ea_white,3rd_party_gamebattles,' +
  '3rd_party_gta,3rd_party_gta_locked,3rd_party_gta_white,3rd_party_spotify,3rd_party_spotify_white,3rd_party_twitch,' +
  '3rd_party_twitch_white,3rd_party_twitter,3rd_party_twitter_white,3rd_party_ubisoft,3rd_party_ubisoft_locked,' +
  '3rd_party_ubisoft_white,3rd_party_youtub,3rd_party_youtube,3rd_party_youtube_white,5point_scale_1,' +
  '5point_scale_1_unselected,5point_scale_2,5point_scale_2_unselected,5point_scale_3,5point_scale_3_unselected,' +
  '5point_scale_4,5point_scale_4_unselected,5point_scale_5,5point_scale_5_unselected,accessibility,' +
  'accessibility_controller,accessibility_controller_1,accessibility_controller_1_e,accessibility_controller_1_n,' +
  'accessibility_controller_1_s,accessibility_controller_1_w,accessibility_controller_2,accessibility_controller_2_e,' +
  'accessibility_controller_2_n,accessibility_controller_2_s,accessibility_controller_2_w,accessibility_controller_3,' +
  'accessibility_controller_3_e,accessibility_controller_3_n,accessibility_controller_3_s,accessibility_controller_3_w,' +
  'accessibility_controller_4,accessibility_controller_4_e,accessibility_controller_4_n,accessibility_controller_4_s,' +
  'accessibility_controller_4_w,accessibility_controller_a,accessibility_controller_a_e,accessibility_controller_a_n,' +
  'accessibility_controller_a_s,accessibility_controller_a_usb,accessibility_controller_a_usb_e,' +
  'accessibility_controller_a_usb_n,accessibility_controller_a_usb_s,accessibility_controller_a_usb_w,' +
  'accessibility_controller_a_w,accessibility_controller_arm_adjust,accessibility_controller_aux_4ports,' +
  'accessibility_controller_b,accessibility_controller_b_e,accessibility_controller_b_n,accessibility_controller_b_s,' +
  'accessibility_controller_b_usb,accessibility_controller_b_usb_e,accessibility_controller_b_usb_n,' +
  'accessibility_controller_b_usb_s,accessibility_controller_b_usb_w,accessibility_controller_b_w,' +
  'accessibility_controller_cap_change,accessibility_controller_double,accessibility_controller_double_1,' +
  'accessibility_controller_double_2,accessibility_controller_double_3,accessibility_controller_double_4,' +
  'accessibility_controller_double_usb,accessibility_controller_e,accessibility_controller_n,' +
  'accessibility_controller_orientation_360,accessibility_controller_profile,' +
  'accessibility_controller_ps5_wireless_controller,accessibility_controller_s,accessibility_controller_slot_0,' +
  'accessibility_controller_slot_1,accessibility_controller_slot_2,accessibility_controller_slot_3,' +
  'accessibility_controller_usb,accessibility_controller_usb_e,accessibility_controller_usb_n,' +
  'accessibility_controller_usb_s,accessibility_controller_usb_w,accessibility_controller_w,accolades,' +
  'accolades_good_sport,accolades_helpful,accolades_leader,accolades_welcoming,account_info,account_linkage,' +
  'account_security,add,add_favorites,add_folder,add_friend,add_member,add_person,addons,all,analog_stick_preference,' +
  'app_all_apps,app_explore,app_library_game,app_library_media,app_media_gallery,app_media_galllery,app_my_video,' +
  'app_remote_play,app_share_factory_studio,app_share_play,app_tv_and_video,application,application_authorized,' +
  'arrow_bold_down,arrow_bold_left,arrow_bold_right,arrow_bold_up,arrow_down,arrow_left,arrow_right,arrow_up,av_angle,' +
  'av_audio,av_chaptered_by_game,av_chaptered_by_user,av_closed_caption,av_closed_caption_black,av_closed_caption_blue,' +
  'av_closed_caption_cyan,av_closed_caption_green,av_closed_caption_magenta,av_closed_caption_red,av_closed_caption_white,' +
  'av_closed_caption_yellow,av_control_panel,av_crop,av_display,av_edit,av_image_quality_adjustment,av_move_position,' +
  'av_popup_menu,av_rotate,av_screen_mode_full,av_screen_mode_window,av_subtitles,av_transition_effect,' +
  'av_transition_speed,av_trim,bad,bad_confirmed,battery_almost_empty_charging,battery_charging,battery_empty,' +
  'battery_full,battery_full_charged,battery_half,battery_low,battery_spec_12h,battery_spec_32h_20h,battery_spec_40h,' +
  'battery_spec_charging_fast,battery_spec_longlife,battery_unknown,best_seller,birthday,blog,bluetooth,broadcast,' +
  'broadcast_blocked_scene,broadcast_error,broadcast_live,browse_games,build,camera_disconnected,camera_generic,' +
  'camera_mute,camera_mute_status,camera_preference,campaign,capture_media_done,capture_still,capture_video,' +
  'capture_video_highlight,captures_and_broadcasts,card,cart,cart_security,catalog_classic,catalog_game,' +
  'catalog_sony_pictures,celebrate,challenge,challenge_reward,challenges,challenges_bronze,challenges_generic,' +
  'challenges_gold,challenges_silver,chat_customer_support,chat_priority,chat_security,chat_transcription,close,close_app,' +
  'cloud,cloud_without_plus,codex,collectible,collectible_backer,collectible_backer_reset,collectible_rarity_common,' +
  'collectible_rarity_heroic,collectible_rarity_legendary,collectible_rarity_mythic,collectible_rarity_rare,' +
  'collectible_rarity_uncommon,collection_with_plus,color_blue,color_correction,color_green,color_invert,color_red,' +
  'color_yellow,comments,comments_off,community,compatible_ps5,compatible_ps5_ps5slim,compatible_ps5slim,' +
  'connected_via_psl_bluetooth,connection_to_ps4_connected,connection_to_ps4_not_connected,connection_to_ps4_unstable,' +
  'contrast,control_center,control_contents_forward,control_contents_reverse,control_fast_forward,control_fast_reverse,' +
  'control_frame_forward,control_frame_reverse,control_frame_reversex,control_instant_10s,control_instant_10s_forward,' +
  'control_instant_10s_reverse,control_instant_30s_forward,control_instant_30s_reverse,control_instant_forward,' +
  'control_instant_reverse,control_jump,control_pause,control_play,control_rec,control_repeat,control_repeat_single,' +
  'control_return,control_search_forward,control_search_reverse,control_shuffle,control_skip_ahead,control_skip_ahead_10s,' +
  'control_skip_ahead_15s,control_skip_ahead_2s,control_skip_ahead_30s,control_skip_ahead_5s,control_skip_back,' +
  'control_skip_back_10s,control_skip_back_15s,control_skip_back_2s,control_skip_back_30s,control_skip_back_5s,' +
  'control_skip_forward,control_skip_reverse,control_slow_forward,control_slow_reverse,control_stop,' +
  'controller_key_analog_stick,controller_key_analog_stick_l,controller_key_analog_stick_l_down,' +
  'controller_key_analog_stick_l_left,controller_key_analog_stick_l_left_down,controller_key_analog_stick_l_left_up,' +
  'controller_key_analog_stick_l_right,controller_key_analog_stick_l_right_down,controller_key_analog_stick_l_right_up,' +
  'controller_key_analog_stick_l_up,controller_key_analog_stick_r,controller_key_analog_stick_r_down,' +
  'controller_key_analog_stick_r_left,controller_key_analog_stick_r_left_down,controller_key_analog_stick_r_left_up,' +
  'controller_key_analog_stick_r_right,controller_key_analog_stick_r_right_down,controller_key_analog_stick_r_right_up,' +
  'controller_key_analog_stick_r_up,controller_key_arrow_down,controller_key_arrow_left,controller_key_arrow_right,' +
  'controller_key_arrow_up,controller_key_create,controller_key_drag,controller_key_face_circle,controller_key_face_cross,' +
  'controller_key_face_square,controller_key_face_triangle,controller_key_fn,controller_key_l1,controller_key_l2,' +
  'controller_key_l3,controller_key_multitouch,controller_key_options,controller_key_pinch_in,controller_key_pinch_out,' +
  'controller_key_profile,controller_key_profile_switch,controller_key_ps,controller_key_r1,controller_key_r2,' +
  'controller_key_r3,controller_key_swipe,controller_key_tap,controller_key_tap_double,controller_key_touch_and_hold,' +
  'controller_key_touchpad,controller_manage,controller_profile_reassign,controller_profile_switch,copy,' +
  'countdown_timer_ends_in0,countdown_timer_ends_in_0,countdown_timer_starts_from0,countdown_timer_starts_from_0,' +
  'crash_report,credit_card,cusomer_support,customer_support,customize_menu,date,date_time,delete,devices,disc,' +
  'disc_in_drawer,disc_in_drawer_locked,disc_locked,disc_unknown,discount,discover,display_60fps_1080p,display_8inch_rich,' +
  'display_mode,dive_to_game,documents,done_checked,download,download_error,download_paused,download_upload,' +
  'download_upload_error,ds4_connected_via_usb,dvd_menu,dvd_top_menu,earbuds,earbuds_charging_case,earbuds_left,' +
  'earbuds_right,edge_backbutton,edge_backbutton_assign,edge_backbutton_change,edge_cable_lock,edge_carrying_case,' +
  'edge_fnbutton,edge_fnbutton_options,edge_grip,edge_stick_cap_change,edge_stick_module_change,edge_trigger_stop,' +
  'edge_ultra_customizable,edit,emoji,emoji_category_activities,emoji_category_flags,emoji_category_food,' +
  'emoji_category_nature,emoji_category_objects,emoji_category_smiley,emoji_category_symbols,emoji_category_travel,enter,' +
  'eq_settings,error_critical,error_message_caution,ethernet,ethernet_disconnected_status,ethernet_error,events,exit,' +
  'expired_session_invitation,explicit_content,explicit_content_south_korea,external_link,face_recognition,family,' +
  'favorite,favorite_ps_now,feedback,feeds_activities,file_attachment,file_broken,file_unknown,find_voucher_code,flag,' +
  'flight_mode,folder,following,friend,friend_block_list,friend_custom_list,friend_online,friend_request,friended,from_ps,' +
  'game,game_alerts,game_assists,game_base,game_controller_1,game_controller_2,game_controller_3,game_controller_4,' +
  'game_controller_assist,game_controller_assist_1,game_controller_assist_2,game_controller_assist_3,' +
  'game_controller_assist_4,game_controller_assist_usb,game_controller_double_1,game_controller_double_2,' +
  'game_controller_double_3,game_controller_double_4,game_controller_double_assist_1,game_controller_double_assist_2,' +
  'game_controller_double_assist_3,game_controller_double_assist_4,game_controller_double_assist_usb,' +
  'game_controller_double_usb,game_demo,game_free,game_help,game_list,game_list_folder,game_pass,game_patch,' +
  'game_streaming,game_streaming_with_plus,game_trial,game_trial_with_plus,games_and_apps,games_day1_with_plus,' +
  'games_digital_and_disc,games_exclusive,games_exclusive_with_plus,genre,getting_game,gift,good,good_confirmed,grid,' +
  'grief_report,hardware_key_function,headphone,headset,headset_boom_mic,headset_wired,health_and_safety,hint,history,' +
  'home,hot,human_interface_device,hundred_of_games,image_and_video,image_loading,immersion,in_game_post,' +
  'in_game_purchases,in_game_purchasesx,information,initialization,interactive,internet_browser,internet_browser_default,' +
  'internet_browser_pointer,key_arrow_down,key_arrow_left,key_arrow_right,key_arrow_up,key_assign,key_backspace,' +
  'key_combine_,key_guide,key_new_line,key_shift_lock,key_shift_off,key_shift_on,key_space,keyboard,lamp_appear_offline,' +
  'lamp_online,lamp_standby,language,leader,linegraph_curve_1,linegraph_curve_2,linegraph_curve_3,linegraph_curve_4,' +
  'linegraph_curve_5,linegraph_curve_default,linegraph_curve_digital,linegraph_curve_dynamic,linegraph_curve_precise,' +
  'linegraph_curve_quick,linegraph_curve_steady,list,lock,locked_content,login,logout,loyalty_status_level1,' +
  'loyalty_status_level2,loyalty_status_level3,loyalty_status_level4,loyalty_status_level5,m2_storage,' +
  'map_current_location,map_marker,member,messages,mic,mic_disconnected,mic_error,mic_mute,mic_mute_status,' +
  'mic_mute_status_caution,mic_preference,mic_speaking,mouse,mouse_keyboard,multi_selection,multiplay_competitive,' +
  'multiplay_coop,multitasking_pin_to_side,multitasking_pin_to_side_stop,multitasking_pinp,multitasking_pinp_stop,music,' +
  'music_and_video,nasne,network,network_caution,network_connection_test,network_disconnected,network_disconnected_status,' +
  'network_error,new,new_arrival,new_arrival_game,new_message,no_operation_allowed,noise_ai_rejection,noise_canceling,' +
  'notification,notification_off,number0,number1,number2,number3,number4,number5,number6,number7,number8,number9,' +
  'number_of_online_players,number_of_online_playersx,online_communication,online_multiplay,online_play,' +
  'online_play_and_ps_plus,online_playx,online_storage,online_storage_without_plus,online_with_psplus_membership,option,' +
  'overlay_display,p2p_relay,parental_controls,party,party_chat_game,party_error,party_exit,party_preference,passkeys,pc,' +
  'people,people_locked,people_security,person,person_online,photo,photo_shoot,photo_storing_done,pinned,planarmagnetic,' +
  'played_unknown_entitlement,played_with_friends,player_cross_platform,pocketstation,power,power_options,power_restart,' +
  'power_save,power_turn_off,pre_load_and_play,pre_load_and_voucher,press,printer,privacy_settings,profile_edit,ps3,ps4,' +
  'ps4_pro,ps4_ps5_pc,ps4_remote_play,ps5,ps5_caution,ps5_hd_camera,ps5_media_remote,ps5_pc,ps5_wireless_controller,' +
  'ps5_wireless_controller_edge,ps5_wireless_earbuds,ps5_wireless_earbuds_charging_case,ps5_wireless_headset,' +
  'ps5_wireless_headset_elite,ps5_wireless_headset_elite_hanger,ps5_wireless_headset_elite_mic,ps_button,ps_exclusive,' +
  'ps_goods,ps_loyalty_points,ps_network,ps_now,ps_now_locked,ps_plus,ps_plus_locked,ps_plus_upgrade,ps_shapes,' +
  'ps_shapes_line,ps_shapes_square,ps_stars_level1,ps_stars_level2,ps_stars_level3,ps_stars_level4,ps_stars_level5,' +
  'ps_stars_on_dark,ps_stars_on_light,ps_stars_points,ps_store,ps_user,ps_video,ps_vue,pscamera,psl,psl_charging_case,' +
  'psl_earbuds,psl_earbuds_left,psl_earbuds_right,psl_headset,psl_headset_wired,psl_usb,psmove,psmove_double,' +
  'psmove_pscamera,psmove_racing_wheel,psone,psp,psportal,psportal_gaming_fast,psportal_hand,psvita,psvita_tv_dolce,psvr,' +
  'psvr2,psvr2_adjust_visibility,psvr2_eye_tracking,psvr2_headset_motion_controller,' +
  'psvr2_headset_motion_controller_vibration,psvr2_headset_vibration,psvr2_motion_controller,psvr2_motion_controller_left,' +
  'psvr2_motion_controller_right,psvr2_motion_controller_trigger_effect,psvr2_motion_controller_trigger_effect_vibration,' +
  'psvr2_motion_controller_vibration,psvr2_playermode,psvr2_playermode_roomscale,psvr2_playermode_sitting,' +
  'psvr2_playermode_standing,psvr2_power,psvr2_set_play_area,psvr_adjust_vr_headset_position,psvr_aimcontroller,' +
  'psvr_aimcontroller_pscamera,psvr_and_psvr2,psvr_confirm_your_position,psvr_func_reset_screen_mode,psvr_power,' +
  'psvr_pscamera,psvr_pscamera_psmove,psvr_reset_screen_mode,psvr_screen_brightness,psvr_screen_size,qr_code,' +
  'qr_code_error,quick_and_easy,quick_menu,quick_menux,rated,rating,rating_empty,rating_empty_hovered,rating_half,' +
  'reaction,redeem_codes,region,region_code_bd_a,region_code_bd_b,region_code_bd_c,region_code_dvd_1,region_code_dvd_2,' +
  'region_code_dvd_3,region_code_dvd_4,region_code_dvd_5,region_code_dvd_6,remote_controller,remote_play_blocked_scene,' +
  'remote_play_disconnected_status,remote_play_exit,remote_play_stop,remove,remove_collectible,remove_favorites,' +
  'remove_from_this_folder,remove_person,reply,request_to_watch,returns,rotate_left,rotate_right,save_screenshot,' +
  'save_video,saved_data,saved_data_memory,screen_and_video,screen_video,search,second_screen,security,security_presets,' +
  'selected,send_invitation,send_message,set_cover_thumbnail,settings,settings_initial_setup,settings_preference,share,' +
  'share_and_broadcasts,share_android,share_ios,share_music_information,share_play,share_play_cannot_use_controller,' +
  'share_play_stop,share_screen,share_screen_stop,share_screenshot,share_security,share_video,shipping,shipping_express,' +
  'shipping_special,signup,singstar_mic,smartphone,smartphone_tablet,sort_filter,sound,sound_error,sound_input,' +
  'sound_level_game_up_party_down,sound_level_party_up_game_down,sound_mute,sound_mute_status,sound_output,' +
  'sound_preference,sound_screen,sound_speaking,spectator,spoiler_warning,sticker,storage,storage_caution,' +
  'storage_management_free_space,storage_management_games_and_apps,storage_management_media_gallery,' +
  'storage_management_saved_data,storage_management_system_reserved,story_progress,story_progress_sub,stream_and_download,' +
  'subscription,support_game,support_settings_features,surround_disable,surround_off,surround_off_status,surround_on,' +
  'switch_operation,switcher,system,system_security,system_update,tag_pc,tag_ps3,tag_ps4,tag_ps5,tag_ps5_ps4,tag_ps_vita,' +
  'team,text_add,text_bold,text_color,text_justification_center,text_justification_left,text_justification_right,' +
  'text_size,text_to_speech,text_typeface,texture_app_broken,texture_app_fallback,texture_app_unknown,tournament,' +
  'tournaments_bronze,tournaments_gold,tournaments_silver,transfers,trending,trigger_effect,trigger_effect_vibration,' +
  'trigger_preference,trophies,trophies_disconnected_status,trophiesx,trophy_grade1_platinum,trophy_grade2_gold,' +
  'trophy_grade3_silver,trophy_grade4_bronze,trophy_grade_hidden,trophy_locked,trophy_rank_01,trophy_rank_02,' +
  'trophy_rank_03,trophy_rank_04,trophy_rank_05,trophy_rank_06,trophy_rank_07,trophy_rank_08,trophy_rank_09,' +
  'trophy_rank_10,trophy_rank_levelup,trophy_rarity1_ultrarare,trophy_rarity2_veryrare,trophy_rarity3_rare,' +
  'trophy_rarity4_common,troubleshoot,tv,tv_mute,ui_integration_ps5,undo,unlock,update,upgrade,upload,upload_error,' +
  'upload_to_online_storage,upload_to_online_storage_without_plus,usb_music_player,usb_storage,users_guide,' +
  'users_guide_discover,users_guide_health_and_safety,verified_user_badge,vibration,vibration_preference,video,video_allm,' +
  'video_blocked_scene,video_resolution_1080,video_resolution_4k,video_resolution_720,video_storing_done,video_vrr,visual,' +
  'voice,voice_command,vote_to_play,vss3d_audio,watched_video,wifi,wifi_disconnected_status,wifi_error,wifi_low,' +
  'wifi_lowest,wifi_mid,wired,xmb,xmb_with_plus,zoom_in,zoom_out,zoom_reset').split(',');
const PAGE = 96;
// Zhi's examples for each field (FIELDS_EN hints) first, then the whole list.
const SUGGEST = {
  powerBtnIcon: ['power', 'power_options', 'power_restart', 'power_turn_off', 'power_save'], trophyBtnIcon: ['trophies', 'trophy_grade1_platinum', 'trophy_grade2_gold'],
  padInfoIcon: ['ps5_wireless_controller', 'ps5_wireless_controller_edge', 'game_controller_1'], searchIcon: ['search', 'trophies'], settingsIcon: ['settings', 'settings_preference'],
  tabsGameIcon: ['game', 'game_list', 'games_and_apps'], tabsMediaIcon: ['music_and_video', 'app_library_media', 'video'],
};
// The icon window: pick a system icon, a controller button (pads = true), or one of the theme's .png icons (with upload).
// -> the value ('' = none) or undefined (closed).
export function pickIcon({ title, value, theme, assets, pads, onUploaded, key }) {
  let closeFn, tab = /\.png$/i.test(value || '') ? 'theme' : pads && PAD_NAMES.includes(String(value).toLowerCase()) ? 'pad' : 'system', shown = PAGE;
  const body = h('div', { class: 'zt-ipick' });
  const search = h('input', { class: 'field', type: 'search', placeholder: t('themes.ed.icon.search'), 'aria-label': t('themes.ed.icon.search'), autocomplete: 'off', spellcheck: 'false' });
  const grid = h('div', { class: 'zt-igrid', role: 'listbox' });
  const more = h('div');
  const cell = (val, pic, label) => h('button', { class: 'zt-icell', type: 'button', role: 'option', 'aria-selected': String(val === value), title: label,
    onclick: () => closeFn(val) }, pic, h('span', { class: 'ell', text: label }));
  const paint = () => {
    const q = search.value.trim().toLowerCase().replace(/[^a-z0-9_.-]/g, '');
    clear(more);
    if (tab === 'system') {
      const first = SUGGEST[key] || [];
      const names = [...first, ...SYSTEM_ICONS.filter((n) => !first.includes(n))].filter((n) => !q || n.includes(q));
      const cells = names.slice(0, shown).map((n) => {
        const img = h('img', { src: '/api/v1/system/icons/' + n, alt: '', loading: 'lazy', decoding: 'async' });
        const c = cell(n, img, n);
        img.addEventListener('error', () => c.remove(), { once: true }); // this firmware has no such icon
        return c;
      });
      if (q && /^[a-z0-9_]+$/.test(q) && !names.includes(q)) cells.unshift(cell(q, h('span', { class: 'zt-ivname', text: '?' }), t('themes.ed.icon.use', { name: q })));
      clear(grid, cells.length ? cells : h('p', { class: 'muted', text: t('common.no_matches') }));
      if (names.length > shown) more.append(h('button', { class: 'btn outline block', type: 'button', onclick: () => { shown += PAGE * 2; paint(); } }, t('themes.web.more')));
    } else if (tab === 'pad') {
      clear(grid, PAD_NAMES.filter((n) => !q || n.includes(q)).map((n) => cell(n, padIcon(n, 32, 'currentColor'), n)));
    } else {
      const files = ((assets && assets.icons) || []).filter((x) => /\.png$/i.test(x.name) && (!q || x.name.toLowerCase().includes(q)));
      const input = h('input', { type: 'file', accept: '.png,image/png', class: 'sr', onchange: async () => {
        const f = input.files[0];
        input.value = '';
        if (!f) return;
        const name = safeName(f.name.replace(/\.[^.]*$/, '') + '.png');
        try {
          await sendFile('PUT', `/themes/${enc(theme)}/assets/icons/${enc(name)}`, f, null, null);
          toast(t('upload.saved.toast', { name }), 'ok');
          if (onUploaded) onUploaded();
          closeFn(name);
        } catch (e) { toastErr(e); }
      } });
      clear(grid, files.length ? files.map((x) => cell(x.name, h('img', { src: assetUrl(theme, 'icons', x.name, x.modified), alt: '', loading: 'lazy' }), x.name))
        : h('p', { class: 'muted', text: t('themes.assets.empty.icons') }));
      more.append(h('label', { class: 'btn outline block', role: 'button', tabindex: '0', onclick: (e) => { e.preventDefault(); input.click(); } }, icon('upload'), t('themes.assets.upload.icons')), input);
    }
  };
  const seg = segmented({ items: [{ id: 'system', label: t('themes.ed.icon.system') }, pads ? { id: 'pad', label: t('themes.ed.icon.pad') } : null,
    { id: 'theme', label: t('themes.ed.icon.theme') }].filter(Boolean), value: tab, onChange: (id) => { tab = id; shown = PAGE; paint(); } });
  search.addEventListener('input', () => { shown = PAGE; paint(); });
  clear(body, seg, search, grid, more);
  paint();
  return openSheet({ title, body, onOpen: (c) => { closeFn = c; },
    actions: [{ label: t('themes.ed.icon.none'), cls: 'outline', value: '' }, { label: t('common.cancel'), cls: 'ghost', value: undefined }] });
}
