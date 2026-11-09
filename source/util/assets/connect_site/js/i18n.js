// The site's own text in the viewer's language (i18n/<locale>.json, en-US is the source and fills missing keys).
// Chosen once, before anything paints (top-level await): this browser's pick (Settings & About) > the console's language
// (GET /health "lang", the HEN's Toolbox language) > the browser's languages > en-US. A new pick reloads the page.
// Entries: "text with {name}" or, for counts, {"one": "{n} game", "other": "{n} games"} (CLDR categories via Intl.PluralRules).
export const LOCALES = {
  'ar-SA': 'العربية', 'de-DE': 'Deutsch', 'en-US': 'English', 'es-ES': 'Español', 'fr-FR': 'Français', 'it-IT': 'Italiano', 'ja-JP': '日本語',
  'ko-KR': '한국어', 'pl-PL': 'Polski', 'pt-BR': 'Português (Brasil)', 'ru-RU': 'Русский', 'th-TH': 'ไทย', 'zh-CN': '简体中文', 'zh-TW': '繁體中文',
};
const KEY = 'lang';
const RTL = new Set(['ar-SA']);

let cur = 'en-US', intl = 'en-US', dict = {}, base = {}, fromConsole = '', plural = null;

const stored = (k) => { try { return localStorage.getItem(k) || ''; } catch { return ''; } };
const store = (k, v) => { try { if (v) localStorage.setItem(k, v); else localStorage.removeItem(k); } catch { /* private mode: this visit only */ } };

// "pl", "pl-PL", "zh-Hant-HK" -> one of LOCALES, or ''.
export function match(tag) {
  if (!tag) return '';
  const t = String(tag).replace('_', '-'), lc = t.toLowerCase(), lang = lc.split('-')[0];
  const exact = Object.keys(LOCALES).find((l) => l.toLowerCase() === lc);
  if (exact) return exact;
  if (lang === 'zh') return /hant|tw|hk|mo/.test(lc) ? 'zh-TW' : 'zh-CN';
  return Object.keys(LOCALES).find((l) => l.split('-')[0] === lang) || '';
}

async function json(url, opts) {
  const r = await fetch(url, opts);
  if (!r.ok) throw new Error(r.status);
  return r.json();
}

async function init() {
  let version = '';
  try {
    const hl = (await json('/api/v1/health', { cache: 'no-store', credentials: 'same-origin', signal: AbortSignal.timeout(3000) })).data || {};
    version = hl.version || '';
    fromConsole = match(hl.lang);
    store(KEY + '.console', fromConsole); // offline next time: still the console's language
  } catch { fromConsole = match(stored(KEY + '.console')); }
  cur = match(stored(KEY)) || fromConsole || (navigator.languages || [navigator.language]).map(match).find(Boolean) || 'en-US';
  intl = cur === 'ar-SA' ? 'ar-SA-u-nu-latn' : cur; // Western digits, like the numbers the console sends inside its texts
  // Versioned by the HEN build: a release caches for a day (static_files.cpp), a dirty dev build revalidates every time.
  const get = (l) => json(`/i18n/${l}.json?v=${encodeURIComponent(version)}`, { cache: !version || /^dirty/.test(version) ? 'no-cache' : 'default' });
  [base, dict] = await Promise.all([get('en-US').catch(() => ({})), cur === 'en-US' ? null : get(cur).catch(() => null)]);
  if (!dict) { dict = base; if (cur !== 'en-US') cur = intl = 'en-US'; } // no file for this language yet: English
  plural = new Intl.PluralRules(intl);
  const html = document.documentElement;
  html.lang = cur;
  html.dir = RTL.has(cur) ? 'rtl' : 'ltr';
}
await init();

export const lang = () => cur;
export const consoleLang = () => fromConsole;
export const picked = () => match(stored(KEY));
// '' = automatic again. The whole page is drawn in one language, so a new one reloads it.
export function setLang(l) { store(KEY, match(l)); location.reload(); }

export const has = (key) => key in dict || key in base;

function entry(key, vars) {
  let v = key in dict ? dict[key] : key in base ? base[key] : key;
  if (v && typeof v === 'object') {
    const n = Number(vars && vars.n);
    v = v[plural.select(n)] ?? v.other ?? '';
  }
  return String(v);
}

const fill = (s, vars) => (vars ? s.replace(/\{(\w+)\}/g, (m, k) => (k in vars ? String(vars[k]) : m)) : s);

// t('payloads.deleted', {name}) -> text.
export const t = (key, vars) => fill(entry(key, vars), vars);

// {name} pieces of a text, a Node var kept as the node.
const pieces = (s, vars) => s.split(/(\{\w+\})/).filter(Boolean).map((p) => {
  const v = /^\{(\w+)\}$/.exec(p);
  return v && v[1] in vars ? (vars[v[1]] instanceof Node ? vars[v[1]] : String(vars[v[1]])) : p;
});

// Rich text for h(): <b>…</b> becomes bold, a {name} var may be a Node (a link, an icon). Text never goes in as HTML.
export function tn(key, vars = {}) {
  return entry(key, vars).split(/(<b>.*?<\/b>)/).filter(Boolean).flatMap((part) => {
    const b = /^<b>(.*)<\/b>$/.exec(part);
    if (!b) return pieces(part, vars);
    const el = document.createElement('b');
    el.append(...pieces(b[1], vars));
    return [el];
  });
}

// --- formatting with the active locale ------------------------------------------------------------

export const fmtNum = (n, o) => new Intl.NumberFormat(intl, o).format(n);
export const fmtPct = (f, digits = 0) => fmtNum(f, { style: 'percent', maximumFractionDigits: digits });

const UNITS = ['B', 'KB', 'MB', 'GB', 'TB'];
export function fmtBytes(n) {
  if (n == null || isNaN(n)) return '–';
  let i = 0;
  while (n >= 1024 && i < UNITS.length - 1) { n /= 1024; i++; }
  const d = i === 0 ? 0 : n < 10 ? 1 : 0;
  return fmtNum(n, { minimumFractionDigits: d, maximumFractionDigits: d }) + '\u00a0' + t('units.' + UNITS[i]);
}

// unix seconds -> "12 Mar 2026, 14:05" in the viewer's language
export const fmtDate = (s) => (s ? new Date(s * 1000).toLocaleString(intl, { dateStyle: 'medium', timeStyle: 'short' }) : '');

// seconds ago -> "just now", "3 minutes ago", "2 days ago"
export function fmtAgo(s) {
  s = Math.max(0, s);
  if (s < 90) return t('time.just_now');
  const rtf = new Intl.RelativeTimeFormat(intl, { numeric: 'auto' });
  if (s < 3600) return rtf.format(-Math.round(s / 60), 'minute');
  if (s < 86400) return rtf.format(-Math.round(s / 3600), 'hour');
  return rtf.format(-Math.round(s / 86400), 'day');
}

// A short span: "45 s", "3 min", "1.5 h".
export function fmtSpan(s) {
  if (s < 60) return t('units.s', { n: Math.ceil(s) });
  if (s < 3600) return t('units.min', { n: Math.ceil(s / 60) });
  return t('units.h', { n: fmtNum(s / 3600, { maximumFractionDigits: 1 }) });
}
