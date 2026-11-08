/* JavaScript evaluated ahead of every page script (script_injector.cpp,
 * inject()): x5Guard's diagnostics reporter, one per script, and the module
 * capture all scripts share. A script asks for its reporter with
 *   var diag = (globalThis.__aniketosDiag || <a no-op>)('HomeScript');
 * diag(what, ok, detail) reports one shape the script looked for, once per
 * app start, as "ANIKETOS:diag|<component>|<what>|<1|0>|<detail>", which
 * the native side hands to X5Guard::Diag::Note. A shape reported missing
 * and found later is reported again as found; nothing else repeats, so a
 * call per render costs a lookup. Detail: ASCII, at most 120 characters,
 * never the user's data. diag.summary(required, optional[, what]), at a
 * fixed moment: each required shape not found yet is a miss, the optional
 * ones (modules an app loads on demand) are only listed, under `what`
 * ('summary' by default), after the module system seen so far
 * ("modules: webpack(call, 1234)").
 *
 * globalThis.__aniketosModules(onModule, diag[, what[, holdMs]]): onModule
 * (module, id) for each module of the bundle right after it has run, each
 * module once, and diag(what || 'module system', true) at the first one.
 * Modules are caught by every route a bundle can have, put in before it
 * runs:
 * - webpack, factory.call(exports, module, exports, require): a trap on
 *   Function.prototype.call; each require with a factory table (require.m)
 *   has every factory in it wrapped, and the modules in its cache that ran
 *   before are reported at once. Every table is taken, so a small one of a
 *   library inside a module does not hide the app's.
 * - webpack chunks pushed onto the jsonp array, [chunkIds, {id: factory}]:
 *   a trap on Array.prototype.push, and on the push the runtime puts on
 *   that array, wraps their factories before the runtime copies them, and
 *   a wrapped factory hands over its require. This is the route of a
 *   runtime that runs factories without .call.
 * - Metro, a global __d(factory, id, deps) per module: a setter on
 *   globalThis.__d wraps each define's factory.
 * The two traps are taken out holdMs (8 s by default) after the bundle
 * starts.
 *
 * Kept to plain ES5, ASCII only. Every script and config says globalThis,
 * which an older engine (5.50's libSceJsc) may lack: it is set to the
 * global object first. */
R"JS(if (typeof globalThis === 'undefined')
  (function () { this.globalThis = this; })();
(function () {
  if (typeof globalThis.__aniketosDiag === 'function') return;
  globalThis.__aniketosDiag = function (component) {
    var seen = {};
    var diag = function (what, ok, detail) {
      var v = ok ? 1 : 0;
      if (seen[what] === 1 || seen[what] === v) return;
      seen[what] = v;
      try {
        console.log('ANIKETOS:diag|' + component + '|' + what + '|' + v + '|' +
                    String(detail === undefined ? '' : detail)
                        .replace(/[^ -~]/g, '?').slice(0, 120));
      } catch (e) {}
    };
    diag.summary = function (required, optional, what) {
      try {
        var missing = [], later = [], i;
        for (i = 0; i < required.length; i++)
          if (seen[required[i]] !== 1) {
            diag(required[i], false, 'not found in the first seconds');
            missing.push(required[i]);
          }
        for (i = 0; optional && i < optional.length; i++)
          if (seen[optional[i]] !== 1) later.push(optional[i]);
        var modules = globalThis.__aniketosModules;
        /* the module system first: the detail is cut at 120 characters */
        diag(what || 'summary', !missing.length,
             'modules: ' + (modules && modules.describe ? modules.describe()
                                                        : 'no capture') +
             '; ' +
             (missing.length ? 'missing: ' + missing.join(',')
                             : 'all ' + required.length + ' found') +
             (later.length ? '; not loaded yet: ' + later.join(',') : ''));
      } catch (e) {}
    };
    return diag;
  };
})();
(function () {
  if (typeof globalThis.__aniketosModules === 'function') return;
  var listeners = [];
  /* the largest webpack factory table and the route it came by */
  var S = { table: null, size: 0, route: '', bare: false, chunks: 0,
            metro: 0 };
  var tables = [];
  /* each module once, whichever route shows it first */
  function notify(module, id) {
    if (!module || typeof module !== 'object' || module.__aniketosSeen) return;
    try {
      Object.defineProperty(module, '__aniketosSeen', { value: true });
    } catch (e) { return; }
    for (var i = 0; i < listeners.length; i++)
      try { listeners[i](module, id); } catch (e2) {}
  }
  /* A factory that reports its module once it has run. Webpack's take
     (module, exports, require), Metro's (global, require, [importDefault,
     importAll,] module, exports, deps): the module is the argument whose
     exports is the next one. */
  function wrapFactory(factory, id) {
    var wrapped = function () {
      var a = arguments, module = null, i;
      for (i = 0; i + 1 < a.length; i++)
        if (a[i] && typeof a[i] === 'object' && a[i].exports === a[i + 1]) {
          module = a[i];
          break;
        }
      if (i === 0 && typeof a[2] === 'function' && a[2].m)
        capture(a[2], 'chunk', module);
      var result = factory.apply(this, a);
      notify(module, id);
      return result;
    };
    wrapped.__aniketosWrap = true;
    return wrapped;
  }
  function count(table) {
    var n = 0;
    for (var id in table) if (typeof table[id] === 'function') n++;
    return n;
  }
  /* A webpack require: every factory in its table wrapped once, and the
     modules in its cache that already ran reported now (`running`, whose
     factory is about to run, when it returns). */
  function capture(req, route, running) {
    var table = req.m;
    if (!table || typeof table !== 'object' || tables.indexOf(table) >= 0)
      return;
    tables[tables.length] = table;
    try {
      for (var id in table)
        if (typeof table[id] === 'function' && !table[id].__aniketosWrap)
          table[id] = wrapFactory(table[id], id);
      var size = count(table);
      if (size > S.size) { S.size = size; S.table = table; S.route = route; }
      var cache = req.c;
      if (cache && typeof cache === 'object')
        for (var key in cache) {
          var module = cache[key];
          if (module && module !== running && module.l !== false &&
              module.loaded !== false)
            notify(module, key);
        }
    } catch (e) {}
  }
  /* A webpack chunk, [chunkIds, {id: factory}, ...]: its factories wrapped
     where they are and in the tables known (a runtime copies them into its
     table before passing the chunk on). */
  function isChunk(chunk) {
    var ids = chunk[0], mods = chunk[1], i;
    if (chunk.length > 5 || !Array.isArray(ids) || !ids.length || !mods ||
        typeof mods !== 'object')
      return false;
    for (i = 0; i < ids.length; i++)
      if (typeof ids[i] !== 'number' && typeof ids[i] !== 'string')
        return false;
    for (i in mods)
      if (typeof mods[i] !== 'function' || mods[i].length > 3) return false;
    return true;
  }
  function wrapChunk(mods) {
    S.chunks++;
    for (var id in mods) {
      var factory = mods[id];
      if (factory.__aniketosWrap) continue;
      var wrapped = wrapFactory(factory, id);
      mods[id] = wrapped;
      for (var t = 0; t < tables.length; t++)
        if (tables[t][id] === factory) tables[t][id] = wrapped;
    }
  }
  /* The traps. Webpack's jsonp push hands each chunk on to the push it
     found at its start, this one: later chunks still come through here
     after the trap is out, at the cost of a check per push on that array. */
  var originalCall = Function.prototype.call;
  var originalPush = Array.prototype.push;
  var hold = 8000, since = 0;
  function release() {
    var left = hold - (Date.now() - since);
    if (left > 0) {
      setTimeout(release, left);
      return;
    }
    if (Function.prototype.call === callTrap)
      Function.prototype.call = originalCall;
    if (Array.prototype.push === pushTrap) Array.prototype.push = originalPush;
  }
  function callTrap(thisArg, module, exports, req) {
    if (arguments.length >= 4 && typeof req === 'function' && module &&
        typeof module === 'object' && module.exports === exports &&
        exports === thisArg && !this.__aniketosWrap) {
      if (req.m) capture(req, 'call', module); else S.bare = true;
      var result = originalCall.apply(this, arguments);
      notify(module, module.i !== undefined ? module.i : module.id);
      return result;
    }
    if (!since && typeof setTimeout === 'function') {
      since = Date.now();
      setTimeout(release, hold);
    }
    return originalCall.apply(this, arguments);
  }
  function pushTrap(chunk) {
    if (arguments.length === 1 && Array.isArray(chunk) && chunk.length >= 2 &&
        isChunk(chunk))
      try { wrapChunk(chunk[1]); } catch (e) {}
    return originalPush.apply(this, arguments);
  }
  /* Webpack's runtime takes the jsonp array's push as
     array.push.bind(array) and puts its own on the array, which copies
     each chunk into its table before passing it on: a runtime that runs
     factories without .call shows only through a factory wrapped here. So
     the array that binds this push gets a `push` property whose setter
     wraps the runtime's: each chunk is wrapped before it is copied. */
  function watchArray(array) {
    if (!Array.isArray(array) || array.__aniketosPush) return;
    var push = null;
    Object.defineProperty(array, '__aniketosPush', { value: true });
    Object.defineProperty(array, 'push', {
      configurable: true,
      get: function () { return push || pushTrap; },
      set: function (fn) {
        push = typeof fn !== 'function' ? fn : function (chunk) {
          if (Array.isArray(chunk) && chunk.length >= 2 && isChunk(chunk))
            try { wrapChunk(chunk[1]); } catch (e) {}
          return fn.apply(this, arguments);
        };
      }
    });
  }
  pushTrap.bind = function (array) {
    try { watchArray(array); } catch (e) {}
    return Function.prototype.bind.apply(this, arguments);
  };
  Function.prototype.call = callTrap;
  Array.prototype.push = pushTrap;
  /* Metro: each define's factory wrapped. A webpack bundle never sets __d. */
  function wrapDefine(define) {
    if (typeof define !== 'function') return define;
    return function (factory, id) {
      if (typeof factory !== 'function') return define.apply(this, arguments);
      S.metro++;
      var args = Array.prototype.slice.apply(arguments);
      args[0] = wrapFactory(factory, id);
      return define.apply(this, args);
    };
  }
  var define = wrapDefine(globalThis.__d);
  try {
    Object.defineProperty(globalThis, '__d', {
      configurable: true, enumerable: false,
      get: function () { return define; },
      set: function (value) { define = wrapDefine(value); }
    });
  } catch (e) {}
  /* "webpack(call, 1234)": the route and size of the largest table */
  function describe() {
    var parts = [];
    if (S.metro) parts[parts.length] = 'metro(__d, ' + S.metro + ')';
    if (S.table)
      parts[parts.length] = 'webpack(' + S.route + ', ' + count(S.table) + ')';
    else if (S.bare || S.chunks)
      parts[parts.length] = 'webpack(' + (S.bare ? 'bare' : 'chunk') + ', 0)';
    return parts.join('+') || 'none seen';
  }
  globalThis.__aniketosModules = function (onModule, diag, what, holdMs) {
    var first = true;
    if (holdMs > hold) hold = holdMs;
    listeners[listeners.length] = function (module, id) {
      if (first) {
        first = false;
        if (diag) diag(what || 'module system', true, describe());
      }
      onModule(module, id);
    };
  };
  globalThis.__aniketosModules.describe = describe;
})();)JS"
