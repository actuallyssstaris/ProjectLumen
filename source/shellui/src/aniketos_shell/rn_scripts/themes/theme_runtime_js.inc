/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* The theme runtime (themes contract, section 4.5): evaluated in a themed app
 * after `aniketos-theme-config.js` (globalThis.__aniketosTheme = {app, name,
 * values, debug}) and before the theme modules and the app's bundle. It makes
 * globalThis.__aniketosThemeRT once:
 *
 *   T.app, T.name, T.V          the app tag, the theme name, its values
 *   T.React, T.rn               filled as the bundle's modules load
 *   T.errors, T.off             throws so far; off[module] after 5 throws
 *   T.HIDE                      an element hook returns it to draw nothing
 *   T.log(text), T.done(what), T.fail(where, e)
 *   T.fontSize(px)              the nearest FontSizePS size, 0 when unknown
 *   T.color(s)                  s when '#rrggbb' or '#rrggbbaa', else ''
 *   T.register({name, apps, module, styles, created, element, ready})
 *   helpers: T.fontStyle, T.align, T.shift, T.hasStyle, T.rgba, T.replace
 *   round 2 (contract r2 0.2.2, 8.2):
 *   T.layout                    the personal layout (folders, covers, ...)
 *   T.component(name, body, channels, pre)  a function component of
 *                               ours: its hooks first, then pre(props) (the
 *                               bundle's hooks, run even when switched off),
 *                               the body(props, pre's result) in a try/catch
 *                               (a throw draws props.fallback or nothing);
 *                               redrawn on T.changed(channel)
 *   T.listen(ch, f), T.changed(ch)
 *   T.add(original, extras)     the original element with ours after it
 *   T.front(key, make)          an element of ours over the Home (the home
 *                               module draws them in the root's last child)
 *   T.measure(id, props)        props that report the element's box
 *   T.say(event, detail)        ANIKETOS:theme|<event>|<detail>
 *   T.FocusLayer, T.useLink, T.rnps, T.Icon  found by shape
 *   round 4: T.sayJson(event, object), T.measureInst(inst, cb), T.boxes
 *   (the last boxes sent; channel 'boxes' on each report)
 *   round 5: T.measureOnly (no theme: Home measured for the editor only,
 *   cfg.measure), T.boxHooks (fn(boxes) before a report is sent); T.report
 *   at most once a second, coalesced
 *   modules may have render(type, props, make): undefined keeps the
 *   element; an element replaces it (make(type, props) is the app's own
 *   maker, so what it makes is never seen by the hooks again)
 *
 * One listener on the prelude's module feed (__aniketosModules, never a trap
 * of its own) finds React, react-native and the JSX runtime by what they
 * export, then hands every module to the registered modules of this app.
 * StyleSheet.create is replaced once (hooks change a sheet before it is
 * created); jsx/jsxs are wrapped once, or React.createElement when the app
 * starts without a JSX runtime (5.50). Every hook call is guarded: a throw
 * is logged, the original arguments are used, and five throws switch that
 * module off. The way modules, StyleSheet and jsx are hooked follows Zhi's
 * theme.js (hookStyleSheet, hookJsx, afterModule, fontSize).
 *
 * Plain ES5, ASCII only. */
R"JS((function () {
  if (typeof globalThis === 'undefined')
    (function () { this.globalThis = this; })();
  var cfg = globalThis.__aniketosTheme;
  if (!cfg || typeof cfg !== 'object' || globalThis.__aniketosThemeRT) return;
  var mods = [];
  var S = { logs: 0, sizes: null, styleHooked: false, jsxHooked: false,
            ceHooked: false, ran: false, readyDone: false, doneList: [],
            doneSeen: {} };
  var T = globalThis.__aniketosThemeRT = {
    app: String(cfg.app || ''), name: String(cfg.name || ''),
    V: cfg.values && typeof cfg.values === 'object' ? cfg.values : {},
    debug: !!cfg.debug, React: null, rn: null, jsx: null,
    errors: 0, off: {}, HIDE: {},
    layout: cfg.layout && typeof cfg.layout === 'object' ? cfg.layout : null,
    FocusLayer: null, useLink: null, rnps: null, Icon: null,
    measureOnly: !!cfg.measure, boxHooks: []
  };
  var diag = (globalThis.__aniketosDiag || function () {
    var f = function () {};
    f.summary = f;
    return f;
  })('ThemeRuntime');

  /* console text: printable ASCII only, cut */
  function ascii(text, max) {
    return String(text).replace(/[^ -~]/g, '?').slice(0, max);
  }
  function say(kind, text) {
    try { console.log('ANIKETOS:theme|' + kind + '|' + ascii(text, 300)); }
    catch (e) {}
  }
  T.say = function (event, detail) { say(event, detail); };
  /* round 4: an event whose detail is a JSON object, kept ASCII (\u escapes) */
  T.sayJson = function (event, o) {
    try {
      console.log('ANIKETOS:theme|' + event + '|' + JSON.stringify(o).replace(/[\u007f-\uffff]/g,
        function (c) { return '\\u' + ('0000' + c.charCodeAt(0).toString(16)).slice(-4); }));
    } catch (e) {}
  };
  T.log = function (text) {
    if (S.logs >= 200) return;
    S.logs++;
    say('log', T.app + ': ' + text);
  };
  T.done = function (what) {
    what = ascii(what, 80);
    if (S.doneSeen[what]) return;
    S.doneSeen[what] = true;
    S.doneList.push(what.replace(/[ ,|=]/g, '_'));
    diag(what, true);
  };
  T.fail = function (where, e) {
    T.errors++;
    var text = e && e.message ? e.message : String(e);
    if (T.errors <= 50) say('error', T.app + ': ' + where + ': ' + text);
  };

  /* Text takes only FontSizePS sizes (any other is a fatal error): the
     nearest one, 5X sizes left out; 0 without a table, and then the caller
     leaves fontSize unset. Zhi's fontSize(). */
  T.fontSize = function (px) {
    px = Number(px);
    if (!(px > 0)) return 0;
    if (!S.sizes || !S.sizes.length) {
      S.sizes = [];
      var table = T.rn && T.rn.FontSizePS;
      if (table && typeof table === 'object')
        for (var name in table)
          if (typeof table[name] === 'number' && table[name] > 0 &&
              name.indexOf('5X') < 0)
            S.sizes.push(table[name]);
      if (!S.sizes.length) return 0;
      diag('FontSizePS', true, S.sizes.length + ' sizes');
    }
    var best = 0;
    for (var i = 0; i < S.sizes.length; i++)
      if (!best || Math.abs(S.sizes[i] - px) < Math.abs(best - px))
        best = S.sizes[i];
    return best;
  };
  T.color = function (s) {
    return typeof s === 'string' && /^#[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(s)
               ? s : '';
  };
  /* '#rrggbb[aa]' and an opacity -> 'rgba(r, g, b, a)'; '' when not a colour */
  T.rgba = function (s, opacity) {
    s = T.color(s);
    if (!s) return '';
    var a = s.length === 9 ? parseInt(s.slice(7, 9), 16) / 255 : 1;
    var o = Number(opacity);
    if (opacity != null && isFinite(o)) a *= Math.max(0, Math.min(1, o));
    return 'rgba(' + parseInt(s.slice(1, 3), 16) + ', ' +
           parseInt(s.slice(3, 5), 16) + ', ' + parseInt(s.slice(5, 7), 16) +
           ', ' + Math.round(a * 1000) / 1000 + ')';
  };
  /* 'bold', 'italic', 'bold italic', 'element font' -> weight / style. The
     system font has light / medium / bold, upright or italic only; 'element
     font' is the bold italic SST variant, as in ZhiThemes. */
  T.fontStyle = function (v) {
    var out = {};
    if (typeof v !== 'string' || !v) return out;
    v = v.replace(/^\s+|\s+$/g, '').toLowerCase();
    if (v === 'element font' || v === 'new font') v = 'bold italic';
    var parts = v.split(/\s+/);
    for (var i = 0; i < parts.length; i++) {
      if (parts[i] === 'bold') out.fontWeight = 'bold';
      else if (parts[i] === 'italic') out.fontStyle = 'italic';
    }
    return out;
  };
  var ALIGN = { left: ['left', 'flex-start'], center: ['center', 'center'],
                right: ['right', 'flex-end'] };
  /* 'left' | 'center' | 'right' -> textAlign (or justifyContent with flex) */
  T.align = function (v, flex) {
    var a = ALIGN[String(v || '').toLowerCase()];
    return a ? a[flex ? 1 : 0] : null;
  };
  /* a translate added to a style object's transform */
  T.shift = function (style, x, y) {
    x = Number(x) || 0;
    y = Number(y) || 0;
    if ((!x && !y) || !style || typeof style !== 'object') return;
    var t = Array.isArray(style.transform) ? style.transform.slice() : [];
    if (x) t.push({ translateX: x });
    if (y) t.push({ translateY: y });
    style.transform = t;
  };
  /* is `target` the style or inside a style array */
  T.hasStyle = function (st, target) {
    if (st == null || target == null) return false;
    if (st === target) return true;
    if (!Array.isArray(st)) return false;
    for (var i = 0; i < st.length; i++)
      if (T.hasStyle(st[i], target)) return true;
    return false;
  };
  /* o[name] = value, through a getter when the property is not writable */
  T.replace = function (o, name, value) {
    try { o[name] = value; } catch (e) {}
    if (o[name] !== value) {
      try {
        Object.defineProperty(o, name, {
          enumerable: true, configurable: true,
          get: function () { return value; }
        });
      } catch (e) {}
    }
    return o[name] === value;
  };

  /* ---- round 2: elements of ours (contract r2 0.2.2) ---- */
  var CH = {};
  T.listen = function (ch, f) {
    var list = CH[ch] = CH[ch] || [];
    list.push(f);
    return function () {
      var at = list.indexOf(f);
      if (at >= 0) list.splice(at, 1);
    };
  };
  /* the listeners of ch run after this turn (never inside a render) */
  T.changed = function (ch) {
    var list = (CH[ch] || []).slice();
    if (!list.length) return;
    setTimeout(function () {
      for (var i = 0; i < list.length; i++) {
        try { list[i](); } catch (e) { T.fail('listener ' + ch, e); }
      }
    }, 0);
  };
  /* A function component of ours. Its two hooks and pre(props) (the only
     place for the bundle's hooks, e.g. useLink) run first and always, also
     once switched off, so every render calls the same hooks; the body runs
     in a try/catch: a throw draws props.fallback (the app's own element) or
     nothing, and five throws switch the component off (fallback only).
     A throw inside pre itself cannot keep the hook count; it is caught and
     counted the same way. */
  T.component = function (name, body, channels, pre) {
    var fails = 0;
    var C = function (props) {
      var R = T.React;
      var st = R.useState(0), set = st[1];
      R.useEffect(function () {
        var offs = [];
        var bump = function () { set(function (n) { return n + 1; }); };
        for (var i = 0; channels && i < channels.length; i++)
          offs.push(T.listen(channels[i], bump));
        return function () { for (var j = 0; j < offs.length; j++) offs[j](); };
      }, []);
      var fallback = props && props.fallback !== undefined ? props.fallback : null;
      try {
        var early = pre ? pre(props || {}) : undefined;
        if (T.off['component ' + name]) return fallback;
        var out = body(props || {}, early);
        return out === undefined ? null : out;
      } catch (e) {
        T.fail('component ' + name, e);
        if (++fails >= 5 && !T.off['component ' + name]) {
          T.off['component ' + name] = true;
          diag('component ' + name, false, 'switched off after 5 errors');
        }
        return fallback;
      }
    };
    C.displayName = 'Aniketos' + name;
    return C;
  };
  /* the original element followed by ours (each with a stable key) */
  T.add = function (original, extras) {
    var R = T.React;
    if (!R || !extras || !extras.length) return original;
    var kids = [original];
    for (var i = 0; i < extras.length; i++) if (extras[i]) kids.push(extras[i]);
    if (kids.length === 1) return original;
    var Frag = R.Fragment || (T.jsx && T.jsx.Fragment);
    return Frag ? R.createElement.apply(R, [Frag, null].concat(kids)) : original;
  };
  /* elements over the Home: {key, make()} in the order added */
  T.fronts = [];
  T.roots = [];   /* the Home root's styles (the home module finds them) */
  T.front = function (key, make) { T.fronts.push({ key: key, make: make }); };
  /* ---- measured boxes (contract r2 6.2): T.measure(id, props) gives the
     props back with a ref that keeps the host view; T.report() measures
     them all in window coordinates and sends them ---- */
  var MS = { refs: {}, boxes: {}, sent: {}, last: 0, busy: false, again: null };
  var refKeep = typeof WeakMap === 'function' ? new WeakMap() : null;
  T.measure = function (id, props) {
    if (!props || typeof props !== 'object') return props;
    var prev = props.ref;
    var cache = prev && refKeep && (typeof prev === 'object' || typeof prev === 'function')
                    ? refKeep.get(prev) : MS.refs[id];
    var fn = cache && cache[id];
    if (!fn) {
      fn = function (inst) {
        if (inst) MS.boxes[id] = { inst: inst };
        if (typeof prev === 'function') prev(inst);
        else if (prev && typeof prev === 'object') prev.current = inst;
      };
      if (prev && refKeep && (typeof prev === 'object' || typeof prev === 'function')) {
        var per = refKeep.get(prev) || {};
        per[id] = fn;
        refKeep.set(prev, per);
      } else {
        MS.refs[id] = MS.refs[id] || {};
        MS.refs[id][id] = fn;
      }
    }
    var p = {};
    for (var k in props) p[k] = props[k];
    p.ref = fn;
    if (!('collapsable' in p)) p.collapsable = false;
    return p;
  };
  /* round 4: a host view's window box; an Animated or class component is
     measured through its native tag (findNodeHandle + UIManager) */
  T.measureInst = function (inst, cb) {
    if (inst && typeof inst.measureInWindow !== 'function' && typeof inst.getNode === 'function') {
      try { inst = inst.getNode() || inst; } catch (e) {}
    }
    if (inst && typeof inst.measureInWindow === 'function') { inst.measureInWindow(cb); return; }
    var rn = T.rn, ui = rn && rn.UIManager, tag = null;
    try { tag = inst && rn && typeof rn.findNodeHandle === 'function' ? rn.findNodeHandle(inst) : null; }
    catch (e) {}
    if (tag != null && ui && typeof ui.measureInWindow === 'function') ui.measureInWindow(tag, cb);
    else cb();
  };
  T.boxes = {};   /* the last boxes sent: id -> [x, y, w, h] */
  /* every box measured, sent after the last answer or after 1 s with
     whatever arrived (round 4); `strand` stands in for a `tiles` box that
     did not answer, `bar` is the union of the tabs and the right group.
     Round 5: at most one report a second; a call in between is coalesced
     into one report after it (no lifetime cap). */
  T.report = function () {
    var wait = MS.last + 1000 - Date.now();
    if (MS.busy || wait > 0) {
      if (!MS.again)
        MS.again = setTimeout(function () {
          MS.again = null;
          try { T.report(); } catch (e) { T.fail('report', e); }
        }, Math.max(wait, 300));
      return;
    }
    var ids = [];
    for (var id in MS.boxes) ids.push(id);
    var left = ids.length, got = {}, sent = false;
    if (!left) return;
    MS.busy = true;
    var send = function () {
      if (sent) return;
      sent = true;
      MS.busy = false;
      MS.last = Date.now();
      for (var h = 0; h < T.boxHooks.length; h++) {
        try { T.boxHooks[h](got); } catch (e) { T.fail('box hook', e); }
      }
      if (!got.tiles && got.strand) got.tiles = got.strand;
      delete got.strand;
      var a = got.tabs, b = got.system;
      if (a && b) {
        var x = Math.min(a[0], b[0]), y = Math.min(a[1], b[1]);
        got.bar = [x, y, Math.max(a[0] + a[2], b[0] + b[2]) - x, Math.max(a[1] + a[3], b[1] + b[3]) - y];
      }
      var line = '';
      for (var name in got) {
        T.boxes[name] = got[name];
        var item = name + '=' + got[name].join(',');
        if (line && line.length + item.length > 260) {
          say('layout', 'app=' + T.app + line);
          line = '';
        }
        line += ' ' + item;
      }
      if (line) say('layout', 'app=' + T.app + line);
      T.changed('boxes');
    };
    setTimeout(send, 1000);
    ids.forEach(function (name) {
      var inst = MS.boxes[name].inst, done = false;
      var answer = function (x, y, w, h) {
        if (done) return;
        done = true;
        if ([x, y, w, h].every(function (v) { return typeof v === 'number' && isFinite(v); }))
          got[name] = [x, y, w, h].map(Math.round);
        if (--left === 0) send();
      };
      try { T.measureInst(inst, answer); } catch (e) { answer(); }
    });
  };

  /* every hook call guarded; five throws switch the module off */
  function call(m, hook, args) {
    if (T.off[m.name] || typeof m[hook] !== 'function') return undefined;
    try {
      return m[hook].apply(m, args);
    } catch (e) {
      m.__fails = (m.__fails || 0) + 1;
      T.fail(m.name + '.' + hook, e);
      if (m.__fails >= 5) {
        T.off[m.name] = true;
        T.log('module ' + m.name + ' switched off after 5 errors');
        diag('module ' + m.name, false, 'switched off after 5 errors');
      }
    }
    return undefined;
  }
  function anyHas(hook) {
    for (var i = 0; i < mods.length; i++)
      if (typeof mods[i][hook] === 'function') return true;
    return false;
  }
  T.register = function (m) {
    if (!m || typeof m.name !== 'string' || !Array.isArray(m.apps)) return;
    if (m.apps.indexOf(T.app) < 0) return;
    mods.push(m);
    if (S.readyDone) call(m, 'ready', []);
  };

  /* StyleSheet.create: each styles(sheet) hook first, then the original;
     created(sheet, result) when the create gave back another object */
  function hookStyleSheet(rn) {
    var sheet = rn && rn.StyleSheet;
    if (S.styleHooked || !sheet || typeof sheet.create !== 'function') return;
    S.styleHooked = true;
    var create = sheet.create;
    var replaced = function (s) {
      var i;
      if (s && typeof s === 'object')
        for (i = 0; i < mods.length; i++) call(mods[i], 'styles', [s]);
      var r = create.apply(this, arguments);
      if (s && typeof s === 'object')
        for (i = 0; i < mods.length; i++) call(mods[i], 'created', [s, r]);
      return r;
    };
    if (T.replace(sheet, 'create', replaced)) T.done('StyleSheet.create');
    else diag('StyleSheet.create', false, 'not replaceable');
  }

  /* An element: each element(type, props) hook in turn; undefined keeps the
     props, an object replaces them, T.HIDE draws nothing. */
  function elementProps(type, props) {
    var p = props, changed = false;
    for (var i = 0; i < mods.length; i++) {
      var m = mods[i];
      if (typeof m.element !== 'function' || T.off[m.name]) continue;
      var r = call(m, 'element', [type, p]);
      if (r === T.HIDE) return T.HIDE;
      if (r && typeof r === 'object' && r !== p) { p = r; changed = true; }
    }
    return changed ? p : null;
  }
  /* render(type, props, make) hooks (round 2): the first that gives an
     element wins */
  function isRoot(style) {
    for (var i = 0; i < T.roots.length; i++)
      if (T.hasStyle(style, T.roots[i])) return true;
    return false;
  }
  /* the Home's root view: its children and one layer of ours after them */
  function withFronts(type, props, make) {
    var R = T.React, rn = T.rn, made = [];
    for (var i = 0; i < T.fronts.length; i++) {
      var f = T.fronts[i], el = null;
      try { el = f.make(); } catch (e) { T.fail('front ' + f.key, e); }
      if (el) made.push(el);
    }
    if (!made.length || !rn || !rn.View) return undefined;
    var p = {};
    for (var k in props) p[k] = props[k];
    var kids = Array.isArray(props.children) ? props.children.slice()
             : props.children == null ? [] : [props.children];
    kids.push(R.createElement(rn.View, {
      key: 'ak-theme-front', pointerEvents: 'box-none',
      style: { position: 'absolute', left: 0, top: 0, width: 1920, height: 1080 } }, made));
    p.children = kids;
    T.done('front layer');
    return make(type, p);
  }
  function rendered(type, props, make) {
    if (T.fronts.length && T.roots.length && props.style != null && isRoot(props.style)) {
      var fr;
      try { fr = withFronts(type, props, make); } catch (e) { T.fail('front layer', e); }
      if (fr !== undefined) return fr;
    }
    for (var i = 0; i < mods.length; i++) {
      var m = mods[i];
      if (typeof m.render !== 'function' || T.off[m.name]) continue;
      var r = call(m, 'render', [type, props, make]);
      if (r !== undefined) return r;
    }
    return undefined;
  }
  function wrapMaker(fn, kind) {
    var ce = kind === 'createElement';
    var wrapped = function (type, props) {
      if (props && typeof props === 'object') {
        /* createElement(type, props, ...children): the hooks see the
           children in props, as with jsx */
        var seen = props;
        if (ce && arguments.length > 2) {
          seen = {};
          for (var k in props) seen[k] = props[k];
          seen.children = arguments.length === 3 ? arguments[2]
                              : Array.prototype.slice.call(arguments, 2);
        }
        var p = elementProps(type, seen);
        if (p === T.HIDE) return null;
        if (S.render) {
          var self = this, key = arguments[2], extra = arguments.length > 3
              ? Array.prototype.slice.call(arguments, 3) : null;
          var make = ce ? function (t, q) { return fn.call(self, t, q); }
                        : function (t, q) {
                            return fn.apply(self, [t, q, key].concat(extra || []));
                          };
          var r = rendered(type, p || seen, make);
          if (r !== undefined) return r;
        }
        if (p && ce && seen !== props) return fn.call(this, type, p);
        if (p) {
          var args = Array.prototype.slice.call(arguments);
          args[1] = p;
          return fn.apply(this, args);
        }
      }
      return fn.apply(this, arguments);
    };
    wrapped.__aniketosTheme = kind;
    return wrapped;
  }
  function hookJsx(exp) {
    if (S.jsxHooked || !(anyHas('element') || anyHas('render') || T.fronts.length)) return;
    S.render = anyHas('render') || T.fronts.length > 0;
    if (exp.jsx.__aniketosTheme) return;
    var jsx = wrapMaker(exp.jsx, 'jsx'), jsxs = wrapMaker(exp.jsxs, 'jsxs');
    if (T.replace(exp, 'jsx', jsx) && T.replace(exp, 'jsxs', jsxs)) {
      S.jsxHooked = true;
      T.jsx = exp;
      T.done('jsx');
    } else diag('jsx', false, 'not replaceable');
  }
  /* 5.50 (JSC): no JSX runtime, every element is React.createElement */
  function hookCreateElement() {
    if (S.jsxHooked || S.ceHooked || !T.React ||
        !(anyHas('element') || anyHas('render') || T.fronts.length))
      return;
    S.render = anyHas('render') || T.fronts.length > 0;
    var targets = [T.React];
    if (T.React.default && T.React.default !== T.React &&
        typeof T.React.default.createElement === 'function')
      targets.push(T.React.default);
    for (var i = 0; i < targets.length; i++) {
      var o = targets[i];
      if (typeof o.createElement !== 'function' ||
          o.createElement.__aniketosTheme)
        continue;
      if (T.replace(o, 'createElement',
                    wrapMaker(o.createElement, 'createElement')))
        S.ceHooked = true;
    }
    if (S.ceHooked) T.done('createElement');
    else diag('createElement', false, 'not replaceable');
  }
  function ready() {
    if (S.readyDone || !T.React || !T.rn) return;
    S.readyDone = true;
    for (var i = 0; i < mods.length; i++) call(mods[i], 'ready', []);
    /* measured boxes after the first render (the start animation is over
       after a moment) and once more 2 s later */
    try {
      setTimeout(function () { try { T.report(); } catch (e) { T.fail('report', e); } }, 1500);
      setTimeout(function () { try { T.report(); } catch (e) { T.fail('report', e); } }, 3500);
    } catch (e) {}
  }
  /* the first runApplication: the app draws now. Without a JSX runtime by
     then, createElement is wrapped; ready() right after the first render. */
  function hookRegistry(rn) {
    var reg = rn.AppRegistry;
    if (!reg || typeof reg.runApplication !== 'function' ||
        reg.runApplication.__aniketosTheme)
      return;
    var run = reg.runApplication;
    var wrapped = function () {
      if (!S.ran) {
        S.ran = true;
        try { hookCreateElement(); } catch (e) { T.fail('createElement', e); }
      }
      var r = run.apply(this, arguments);
      try { setTimeout(ready, 0); } catch (e) {}
      return r;
    };
    wrapped.__aniketosTheme = true;
    if (!T.replace(reg, 'runApplication', wrapped))
      diag('AppRegistry.runApplication', false, 'not replaceable');
  }

  function findShapes(exp, id) {
    if (!exp || (typeof exp !== 'object' && typeof exp !== 'function')) return;
    if (!T.React && typeof exp.createElement === 'function' &&
        typeof exp.useState === 'function') {
      T.React = exp;
      diag('React', true, 'module ' + id);
    }
    if (!T.rn && 'AppRegistry' in exp && exp.StyleSheet && exp.FontSizePS) {
      T.rn = exp;
      diag('react-native', true, 'module ' + id);
      hookStyleSheet(exp);
      hookRegistry(exp);
    }
    if (typeof exp.jsx === 'function' && typeof exp.jsxs === 'function' &&
        'Fragment' in exp)
      hookJsx(exp);
    /* round 2: the bundle's own parts the added elements use (Zhi's
       afterModule finds them the same way) */
    if (!T.FocusLayer && exp.FocusLayerPS && typeof exp.FocusLayerPS !== 'string') {
      T.FocusLayer = exp.FocusLayerPS;
      diag('FocusLayerPS', true, 'module ' + id);
    }
    if (!T.rnps && exp.OptionsMenuPS && exp.MenuListItemPS &&
        typeof exp.OptionsMenuPS !== 'string') {
      T.rnps = exp;
      diag('OptionsMenuPS', true, 'module ' + id);
    }
    if (!T.useLink && typeof exp.useLink === 'function') {
      T.useLink = exp.useLink;
      diag('useLink', true, 'module ' + id);
    }
    if (!T.Icon && exp.IconPS && typeof exp.IconPS !== 'string') T.Icon = exp.IconPS;
  }
  function onModule(module, id) {
    var exp = module && module.exports;
    if (!exp) return;
    try {
      findShapes(exp, id);
      if (exp.default && exp.default !== exp) findShapes(exp.default, id);
    } catch (e) { T.fail('shapes', e); }
    for (var i = 0; i < mods.length; i++)
      if (typeof mods[i].module === 'function')
        call(mods[i], 'module', [exp, id, module]);
  }
  if (typeof globalThis.__aniketosModules === 'function')
    globalThis.__aniketosModules(onModule, diag, 'theme modules');
  else diag('theme modules', false, 'no module feed (prelude missing)');

  try {
    setTimeout(function () {
      try {
        var need = ['React', 'react-native', 'StyleSheet.create'];
        var later = [];
        if (anyHas('element') || anyHas('render')) later.push('jsx', 'createElement');
        diag.summary(need, later);
      } catch (e) {}
      var off = [];
      for (var k in T.off) if (T.off[k]) off.push(k);
      try {
        console.log('ANIKETOS:theme|alive|app=' + T.app + ' name=' +
                    ascii(T.name, 40).replace(/ /g, '_') +
                    ' done=' + ascii(S.doneList.join(','), 400) +
                    ' errors=' + T.errors + ' off=' + off.join(','));
      } catch (e) {}
    }, 8000);
  } catch (e) {}
  T.log('runtime in, theme ' + T.name);
})();)JS"
