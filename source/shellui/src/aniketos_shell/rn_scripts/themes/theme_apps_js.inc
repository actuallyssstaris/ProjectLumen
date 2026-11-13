/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* Themes: the looks of the other system apps, evaluated as
 * aniketos-theme-apps.js after the theme runtime (theme_runtime_js.inc,
 * globalThis.__aniketosThemeRT) in every themed app (themes contract 4.4).
 * Ported from ZhiThemes' theme.js (game hub title and buttons, hub and Media
 * hiding, Settings and Trophies rows, Options menu filters) and modified for
 * AniketosHEN:
 * - three modules registered with the runtime, each only for its apps and
 *   only when the theme sets one of its fields (stock values register
 *   nothing, so a stock theme costs no element hook);
 * - every part is found by export shape, style keys, testID or native view
 *   name, never by module number; a shape that is missing (5.50, another
 *   firmware) leaves the stock look;
 * - element hooks never mutate the props they are given and never create
 *   elements: they return a copy, T.HIDE or nothing (contract 4.5);
 * - the Options menu filter never removes one of AniketosHEN's own rows
 *   (MENU_ID_ANIKETOS*, MENU_ID_CHEATS*, MENU_ID_TROPHY_UNLOCK_ALL).
 * Not here (see the ws-apps report): the system colour and shape tokens
 * (sysIconColor, sysSwitch*, sysListCorners...) are native PUI style tokens,
 * not React props; menuMove needs an added anchor element.
 * Kept to plain ES5, ASCII only. */
R"JS((function () {
  var T = globalThis.__aniketosThemeRT;
  if (!T || typeof T.register !== 'function' || T.appsScript) return;
  T.appsScript = true;
  var V = T.V || {}, APP = T.app;

  /* ---- helpers ---- */
  function num(v) { v = Number(v); return isFinite(v) ? v : 0; }
  function str(v) { return typeof v === 'string' ? v.replace(/^\s+|\s+$/g, '') : ''; }
  function color(v) { return typeof T.color === 'function' ? T.color(v) : ''; }
  /* the props with some keys replaced; the caller's object stays as it is */
  function copy(props, extra) {
    var out = {}, k;
    for (k in props) out[k] = props[k];
    for (k in extra) out[k] = extra[k];
    return out;
  }
  function withStyle(props, extra) { return copy(props, { style: [props.style, extra] }); }
  function empty(o) { for (var k in o) return false; return true; }
  function hasStyle(st, want) {
    if (st === want) return true;
    if (!Array.isArray(st)) return false;
    for (var i = 0; i < st.length; i++) if (hasStyle(st[i], want)) return true;
    return false;
  }
  function flat(st) {
    try {
      var sheet = T.rn && T.rn.StyleSheet;
      return (sheet && typeof sheet.flatten === 'function' && sheet.flatten(st)) || {};
    } catch (e) { return {}; }
  }
  function typeName(type) {
    if (typeof type === 'string') return type;
    if (!type) return '';
    return type.displayName || type.name || '';
  }
  /* style objects moved once, also when a sheet is made again from them */
  var shifted = [];
  function shift(style, x, y) {
    if ((!x && !y) || !style || typeof style !== 'object' || shifted.indexOf(style) >= 0) return;
    shifted.push(style);
    var t = Array.isArray(style.transform) ? style.transform.slice() : [];
    if (x) t.push({ translateX: x });
    if (y) t.push({ translateY: y });
    style.transform = t;
  }
  /* 'bold', 'italic', 'bold italic'; 'element font' is the SST bold italic */
  function fontStyle(v) {
    var out = {};
    v = str(v).toLowerCase();
    if (v === 'element font') v = 'bold italic';
    var parts = v.split(' ');
    for (var i = 0; i < parts.length; i++) {
      if (parts[i] === 'bold') out.fontWeight = 'bold';
      else if (parts[i] === 'italic') out.fontStyle = 'italic';
    }
    return out;
  }
  function merge(target, extra) { for (var k in extra) target[k] = extra[k]; return target; }
  var ALIGN = { left: 'left', center: 'center', right: 'right' };
  /* a sheet font size: only a FontSizePS value; 0 leaves the size stock */
  function textSize(px) {
    px = num(px);
    return px > 0 && typeof T.fontSize === 'function' ? T.fontSize(px) : 0;
  }
  /* '#rrggbb[aa]' times an opacity -> 'rgba(...)'; null when not a colour */
  function rgba(hex, opacity) {
    var m = /^#?([0-9a-f]{6})([0-9a-f]{2})?$/i.exec(str(hex));
    if (!m) return null;
    var n = parseInt(m[1], 16), a = m[2] ? parseInt(m[2], 16) / 255 : 1;
    if (typeof opacity === 'number') a *= opacity;
    a = Math.max(0, Math.min(1, a));
    return 'rgba(' + (n >> 16 & 255) + ',' + (n >> 8 & 255) + ',' + (n & 255) + ',' +
           Math.round(a * 1000) / 1000 + ')';
  }
  /* an export replaced, also when it is a getter (ZhiThemes' replace) */
  function replace(o, name, fn) {
    try { o[name] = fn; } catch (e) {}
    if (o[name] !== fn) {
      try {
        Object.defineProperty(o, name, { enumerable: true, configurable: true,
                                         get: function () { return fn; } });
      } catch (e) {}
    }
    return o[name] === fn;
  }

  /* ---- game hub and Media hub ---- */
  var hub = { cta: [], title: [], context: null };
  /* the hub opened from the Game Library runs standalone (HubAppContext
     {isStandaloneMode, queryParams}): the Library keeps its buttons,
     trophies and title */
  function fromLibrary() {
    var c = hub.context;
    if (!c) return false;
    if (c.isStandaloneMode) return true;
    try { return /librar/i.test(JSON.stringify(c.queryParams || {})); } catch (e) { return false; }
  }
  function titleLook() {
    var look = {}, x = num(V.titleX), y = num(V.titleY), px = textSize(V.titleFontSize);
    if (x || y) look.transform = [{ translateX: x }, { translateY: y }];
    if (px) look.fontSize = px;
    if (color(V.titleColor)) look.color = color(V.titleColor);
    merge(look, fontStyle(V.titleFontStyle));
    return empty(look) ? null : look;
  }
  /* hub sections to hide, by testID ('x*' = starts with x) */
  var SECTIONS = [
    ['hideTrophies', 'trophies', ['wrapper-trophy-tile', 'trophy-tile', 'consolidated-trophy']],
    ['hideActivities', 'activities', ['uam-strand', 'uam-card', 'uam-*', '*activit*', 'tag-activity']],
    ['hideNews', 'news', ['post-news-section', 'pre-news-section', 'news-grid']],
    ['hideRecommendations', 'recommendations', ['recommendations-section']],
    ['hideTournaments', 'tournaments', ['tournament-section', 'tournament-card', 'summary-tile-tournament',
                                        'wrapper-tournament-tile']],
    ['hideFriends', 'friends', ['wrapper-friends-tile', 'summary-tile-friends']],
    ['hideCommunity', 'community', ['ugc-section', 'socialproof-section', 'social-cover-summary']],
    ['hideHubStore', 'hub store', ['merchandise-section', 'addons-section', 'game-plan-section', 'pvu-section',
                                   'cover-product-offer']],
    ['hideAbout', 'about', ['ucm-about-section', 'pre-about-section']]
  ];
  var hubIds = str(V.hideHubIds) ? str(V.hideHubIds).split(',') : [];
  function matches(pattern, id) {
    pattern = str(pattern);
    if (!pattern) return false;
    var start = pattern.charAt(0) === '*', end = pattern.charAt(pattern.length - 1) === '*';
    var p = pattern.replace(/^\*|\*$/g, '');
    if (!p) return false;
    if (start && end) return id.indexOf(p) >= 0;
    if (end) return id.indexOf(p) === 0;
    if (start) return id.length >= p.length && id.slice(-p.length) === p;
    return id === p;
  }
  function hiddenSection(id) {
    var lib = fromLibrary(), i, j;
    /* without trophies and friends the card row is empty but focusable */
    if (id === 'summary-tile-section' && V.hideTrophies && V.hideFriends && !lib) return 'hub cards';
    for (i = 0; i < SECTIONS.length; i++) {
      if (!V[SECTIONS[i][0]] || (lib && SECTIONS[i][0] === 'hideTrophies')) continue;
      for (j = 0; j < SECTIONS[i][2].length; j++)
        if (matches(SECTIONS[i][2][j], id)) return SECTIONS[i][1];
    }
    for (i = 0; i < hubIds.length; i++)
      if (matches(hubIds[i], id)) return 'hub: ' + str(hubIds[i]);
    return null;
  }
  /* the Activities section by its header text, where it has no testID */
  var TITLE_KEYS = ['title', 'headerText', 'header', 'headerTitle', 'sectionTitle', 'heading', 'label'];
  var ACTIVITY_TITLES = ['activities', 'atividades', 'actividades'];
  function activityTitle(props) {
    for (var i = 0; i < TITLE_KEYS.length; i++) {
      var v = props[TITLE_KEYS[i]];
      if (typeof v === 'string' && ACTIVITY_TITLES.indexOf(str(v).toLowerCase()) >= 0) return true;
    }
    return false;
  }
  /* the "..." button: a button model whose isOverflowButton() is true */
  function isMoreButton(props) {
    for (var k in props) {
      var v = props[k];
      if (v && typeof v === 'object' && typeof v.isOverflowButton === 'function') {
        try { if (v.isOverflowButton()) return true; } catch (e) {}
      }
    }
    return false;
  }
  /* R3 / L3 / triangle hints of the apps hub (key guide props) */
  function isKeyGuide(props) {
    return 'r3' in props && 'l3' in props && 'enableBackground' in props && 'triangle' in props;
  }
  function hubStyles(s) {
    /* the Media hub keeps its sheets (as in ZhiThemes) */
    if (APP !== 'hub' || !s || typeof s !== 'object') return;
    /* game name (text) or logo */
    if (s.logoImage && s.conceptName && s.textTitle) {
      shift(s.textTitle, num(V.titleX), num(V.titleY));
      shift(s.logoImage, num(V.titleX), num(V.titleY));
      var px = textSize(V.titleFontSize);
      if (px) s.conceptName.fontSize = px;
      if (color(V.titleColor)) s.conceptName.color = color(V.titleColor);
      merge(s.conceptName, fontStyle(V.titleFontStyle));
      if (ALIGN[str(V.titleAlign).toLowerCase()]) s.conceptName.textAlign = ALIGN[str(V.titleAlign).toLowerCase()];
      if (V.hideTitle) hub.title.push(s.textTitle, s.logoImage);
      T.done('game title');
    }
    /* the row with Play: hidden when drawn (the Library keeps it) */
    if (s.ctaContainer || s.preCtaContainer) {
      ['ctaContainer', 'preCtaContainer'].forEach(function (k) {
        if (!s[k] || typeof s[k] !== 'object') return;
        shift(s[k], num(V.buttonsX), num(V.buttonsY));
        if (hub.cta.indexOf(s[k]) < 0) hub.cta.push(s[k]);
      });
      T.done('game buttons');
    }
  }
  function hubModule(exp) {
    if (APP !== 'hub' || !exp || typeof exp !== 'object') return;
    /* the Friends who play card is drawn only when this says so */
    if (V.hideFriends) {
      ['useIsFriendsWhoPlayEnabled', 'isFriendsWhoPlayEnabledForUser'].forEach(function (name) {
        var f = exp[name];
        if (typeof f !== 'function' || f.__akTheme) return;
        var no = function () { return false; };
        no.__akTheme = true;
        if (replace(exp, name, no)) T.done('friends (' + name + ')');
      });
    }
    /* the hints are set through useSystemVoice(): its setters do nothing */
    var voice = exp.useSystemVoice;
    if (V.hideHints && typeof voice === 'function' && !voice.__akTheme) {
      var nothing = function () {};
      var silent = function () {
        var r = voice.apply(this, arguments);
        return Array.isArray(r) ? r.map(function (x) { return typeof x === 'function' ? nothing : x; }) : r;
      };
      silent.__akTheme = true;
      if (replace(exp, 'useSystemVoice', silent)) T.done('hints (useSystemVoice)');
    }
  }
  function hubButtons(props) {
    var i;
    if (V.hideButtons && hub.cta.length && props.style != null) {
      for (i = 0; i < hub.cta.length; i++) {
        if (!hasStyle(props.style, hub.cta[i])) continue;
        if (fromLibrary()) return;
        T.done('game buttons hidden');
        return withStyle(props, { display: 'none' });
      }
    }
    /* poster cover (apps, Media hub, pre-purchase game): Start comes in
       mainButtonComponent; in the Media hub the whole poster goes, else it
       could still take the focus */
    if ('mainButtonComponent' in props && 'mainText' in props && !fromLibrary()) {
      if (APP === 'media' && V.hideMediaButtons) {
        T.done('media poster hidden');
        return T.HIDE;
      }
      if (props.mainButtonComponent && ('platforms' in props ? V.hideButtons : V.hideMediaButtons)) {
        T.done('platforms' in props ? 'game buttons hidden (poster)' : 'media buttons hidden');
        return copy(props, { mainButtonComponent: null });
      }
    }
  }
  function hubElement(type, props) {
    if (!props || typeof props !== 'object') return;
    var id = typeof props.testID === 'string' ? props.testID : '', r;
    var v = props.value;
    if (v && typeof v === 'object' && 'isStandaloneMode' in v && 'queryParams' in v) hub.context = v;
    if (APP === 'media' && id) {
      /* without Start the empty focus layers still took the focus */
      if ((id === 'hubsdk-hub-container' || id === 'hub-preview') && V.hideMediaButtons && !fromLibrary()) {
        T.done('media hub hidden (' + id + ')');
        return T.HIDE;
      }
      /* the poster name stands where the game title does: same look */
      if (id === 'poster-main-text') {
        var look = titleLook();
        if (look) {
          T.done('media title look');
          return withStyle(props, look);
        }
      }
    }
    if (V.hideButtons || V.hideMediaButtons) {
      r = hubButtons(props);
      if (r) return r;
    }
    if (V.hideHints && (id === 'mc-key-guide' || isKeyGuide(props))) {
      T.done('hints (key guide)');
      return T.HIDE;
    }
    if (APP !== 'hub') return;
    if (V.hideMore && isMoreButton(props)) {
      T.done('... button');
      return T.HIDE;
    }
    /* the inner Friends who play card */
    if (V.hideFriends && props.emptyHeaderIconId === 'friend') {
      T.done('friends card');
      return T.HIDE;
    }
    if (id) {
      var section = hiddenSection(id);
      if (section) {
        T.done(section);
        return T.HIDE;
      }
    }
    if (V.hideActivities && activityTitle(props)) {
      T.done('activities (title)');
      return T.HIDE;
    }
    /* hideTitle: ZhiThemes shows the title again once the focus is in the
       hub (a Home -> hub relay that is not ported); here it stays hidden
       in the Home's hub and the Library keeps it */
    if (hub.title.length && props.style != null && !fromLibrary()) {
      for (var i = 0; i < hub.title.length; i++)
        if (hasStyle(props.style, hub.title[i])) {
          T.done('game title hidden');
          return withStyle(props, { opacity: 0 });
        }
    }
  }

  /* ---- Settings and Trophies: rows as rounded "pills" ----
     The Settings rows are native views (RCTMenuList*); like every native
     view of the PUI they take backgroundColor, borderRadius, borderColor
     and borderWidth. Popup menu items stay stock. The trophy rows are RN
     views (testID title-list-item). */
  function box(pre) {
    var st = {}, opacity = num(V[pre + 'Opacity']);
    var bg = opacity > 0 && rgba(V[pre + 'Color'], opacity);
    if (bg) st.backgroundColor = bg;
    if (num(V[pre + 'Corners']) > 0) st.borderRadius = num(V[pre + 'Corners']);
    var line = num(V[pre + 'BorderWidth']) > 0 && rgba(V[pre + 'BorderColor']);
    if (line) {
      st.borderWidth = num(V[pre + 'BorderWidth']);
      st.borderColor = line;
    }
    return st;
  }
  var rowStyle = box('sysRow'), trophyStyle = box('sysTrophy');
  if (num(V.sysRowGap) > 0) rowStyle.marginVertical = num(V.sysRowGap) / 2;
  function sysElement(type, props) {
    if (!props || typeof props !== 'object') return;
    var name = typeof type === 'string' ? type : '';
    if (name.indexOf('RCTMenuList') === 0 && name.indexOf('Selectable') < 0 && !props.isPopupMenuItem) {
      var row = {};
      if (!empty(rowStyle)) row.style = [props.style, rowStyle];
      if (V.sysNoSeparators && 'showSeparator' in props && props.showSeparator !== false) row.showSeparator = false;
      if (empty(row)) return;
      T.done('system rows');
      return copy(props, row);
    }
    var list = name === 'RCTListViewPS' || (typeof type === 'function' && typeName(type) === 'ListViewPSBase');
    /* lines between the games: the trophy lists do not pass showSeparator */
    if (list && APP === 'trophy') {
      if (!V.sysTrophies || !V.sysTrophyNoLine || props.showSeparator === false) return;
      T.done('trophy separators off');
      return copy(props, { showSeparator: false });
    }
    var extra = {};
    if (list && APP === 'settings') {
      if (V.sysNoSeparators && props.showSeparator !== false) {
        extra.showSeparator = false;
        T.done('settings list separators off');
      }
      if (name === 'RCTListViewPS' && (num(V.sysListX) || num(V.sysListY))) {
        extra.style = [props.style, { transform: [{ translateX: num(V.sysListX) }, { translateY: num(V.sysListY) }] }];
        T.done('system list moved');
      }
      return empty(extra) ? undefined : copy(props, extra);
    }
    /* list item slots with a fixed height (Network...) grow by the gap, or
       the pills overlap */
    if (APP === 'settings' && name === 'RCTListItemPS' && num(V.sysRowGap) > 0 && props.style != null) {
      var slot = flat(props.style);
      if (typeof slot.height !== 'number') return;
      T.done('settings item slots');
      return withStyle(props, { height: slot.height + num(V.sysRowGap) });
    }
    /* the testID is on several elements of a trophy row: only the native
       box gets the pill; the gap makes the row shorter inside its slot,
       only when the slot height is known */
    if (props.testID === 'title-list-item' && name === 'RCTView' && V.sysTrophies) {
      var st = merge({}, trophyStyle), gap = num(V.sysTrophyGap);
      if (gap > 0) {
        var fl = flat(props.style);
        if (typeof fl.height === 'number') {
          st.height = Math.max(60, fl.height - gap);
          st.marginTop = gap / 2;
          st.marginBottom = num(fl.marginBottom) + gap / 2;
        }
      }
      if (empty(st)) return;
      T.done('trophy rows');
      return withStyle(props, st);
    }
  }

  /* ---- Options menu of the tiles (Home, game hub, Game Library) ---- */
  /* AniketosHEN's own rows are never removed, whatever the theme asks */
  function ours(id) {
    return typeof id === 'string' &&
           (/^MENU_ID_(ANIKETOS|CHEATS)/.test(id) || id === 'MENU_ID_TROPHY_UNLOCK_ALL');
  }
  var MENU_NAMES = { update: ['MENU_ID_CHECK_PATCH'], sync: ['MENU_ID_SAVE_DATA_MANAGEMENT_PS5_AUTO'],
    upload: ['MENU_ID_SAVE_DATA_MANAGEMENT_PS4_MANUAL', 'MENU_ID_SAVE_DATA_MANAGEMENT_PS5_MANUAL'],
    ip: ['MENU_ID_INTELLECTUAL_PROPERTY_NOTICES'], info: ['MENU_ID_APPLICATION_INFORMATION'],
    'delete': ['MENU_ID_APPLICATION_DELETE', 'MENU_ID_APPLICATION_MULTI_DELETE'],
    manage: ['MENU_ID_GAME_DATA_MANAGEMENT'], history: ['MENU_ID_UPDATE_HISTORY'], move: ['MENU_ID_MOVE'],
    close: ['MENU_ID_APPLICATION_CLOSE'], remove: ['MENU_ID_APPLICATION_REMOVE_FROM_HOME'] };
  var hide = (function () {
    var out = { ids: {}, keep: false, any: false };
    var words = str(V.menuHideIds).split(/[,;\s]+/);
    /* PSN items: update, its history, saved data sync (PS4 too), notices, Keep in Home */
    if (V.menuOffline) words = words.concat(['update', 'history', 'sync', 'ip', 'keep',
                                             'MENU_ID_SAVE_DATA_MANAGEMENT_PS4_MANUAL']);
    words.forEach(function (w) {
      w = str(w);
      if (!w) return;
      var l = w.toLowerCase();
      if (l === 'keep') { out.keep = out.any = true; return; }
      if (!MENU_NAMES.hasOwnProperty(l) && w.indexOf('MENU_ID_') !== 0) return;
      (MENU_NAMES.hasOwnProperty(l) ? MENU_NAMES[l] : [w]).forEach(function (id) {
        if (ours(id)) return;
        out.ids[id] = true;
        out.any = true;
      });
    });
    return out;
  })();
  function hidden(id) { return typeof id === 'string' && hide.ids[id] === true && !ours(id); }
  /* the native items (data), and their submenus */
  function menuFilter(items, gone) {
    return items.filter(function (it) {
      if (it && hidden(it.id)) { gone.push(it.id); return false; }
      return true;
    }).map(function (it) {
      if (!it || !Array.isArray(it.subItems)) return it;
      return copy(it, { subItems: menuFilter(it.subItems, gone) });
    });
  }
  function menuModule(exp) {
    if (APP !== 'home' || !exp || typeof exp !== 'object') return;
    var fetchOptions = exp.fetchExperienceOptionsByTitleId;
    if (hide.any && typeof fetchOptions === 'function' && !fetchOptions.__akTheme) {
      var filtered = function () {
        var native = fetchOptions.apply(this, arguments);
        return Promise.resolve(native).then(function (items) {
          if (!Array.isArray(items)) return items;
          var gone = [], list = menuFilter(items, gone);
          if (gone.length) T.done('options menu items removed (' + gone.join(', ') + ')');
          return list;
        });
      };
      filtered.__akTheme = true;
      if (replace(exp, 'fetchExperienceOptionsByTitleId', filtered)) T.done('options menu items');
    }
    var keep = exp.useKeepInHome;
    if (hide.keep && typeof keep === 'function' && !keep.__akTheme) {
      var noKeep = function () {
        var r = keep.apply(this, arguments);
        if (r && typeof r === 'object' && r.keepInHomeComponent) {
          T.done('options menu: Keep in Home removed');
          return copy(r, { keepInHomeComponent: null });
        }
        return r;
      };
      noKeep.__akTheme = true;
      if (replace(exp, 'useKeepInHome', noKeep)) T.done('keep in Home hook');
    }
  }
  /* an item element's key is '<MENU_ID_...>-<index>' */
  function itemId(e) {
    if (!e || typeof e !== 'object') return '';
    if (typeof e.key === 'string' && e.key.indexOf('MENU_ID_') === 0) return e.key.replace(/-\d+$/, '');
    return typeof e.id === 'string' ? e.id : '';
  }
  function menuElement(type, props) {
    if (!props || typeof props !== 'object' || !('contextItems' in props)) return;
    var extra = {};
    if (hide.any && Array.isArray(props.contextItems)) {
      var gone = [];
      var items = props.contextItems.filter(function (e) {
        if (e == null || e === false) return false;
        var id = itemId(e);
        if (hidden(id)) { gone.push(id); return false; }
        return true;
      });
      if (items.length !== props.contextItems.length) {
        extra.contextItems = items;
        if (gone.length) T.done('menu items hidden (' + APP + ': ' + gone.join(', ') + ')');
      }
    }
    if (V.menuNoDim && 'globalItems' in props && 'targetComponent' in props &&
        typeof props.onRequestClose === 'function' && props.dimBackground !== false) {
      extra.dimBackground = false;
      T.done('options menu without dim');
    }
    return empty(extra) ? undefined : copy(props, extra);
  }

  /* ---- registration: only what this theme changes ---- */
  var hubLook = num(V.titleX) || num(V.titleY) || num(V.titleFontSize) > 0 || color(V.titleColor) ||
                str(V.titleFontStyle) || ALIGN[str(V.titleAlign).toLowerCase()] ||
                num(V.buttonsX) || num(V.buttonsY);
  var hubHide = V.hideTitle || V.hideButtons || V.hideMediaButtons || V.hideMore || V.hideFriends ||
                V.hideHints || V.hideHubIds && hubIds.length;
  for (var i = 0; !hubHide && i < SECTIONS.length; i++) hubHide = !!V[SECTIONS[i][0]];
  if (hubLook || hubHide)
    T.register({ name: 'hub', apps: ['hub', 'media'], module: hubModule, styles: hubStyles, element: hubElement });
  if (V.sysOn)
    T.register({ name: 'system', apps: ['settings', 'trophy'], element: sysElement });
  if (hide.any || V.menuNoDim)
    T.register({ name: 'menu', apps: ['home', 'hub', 'library'], module: menuModule, element: menuElement });
  if (V.menuMove && APP === 'home' && typeof T.log === 'function')
    T.log('apps: menuMove is not applied yet (it needs an added anchor element)');
})();)JS"
