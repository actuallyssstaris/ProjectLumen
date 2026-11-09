// "Your consoles": the PS5s on this network that run AniketosHEN (GET /consoles + SSE `consoles`), opened from the
// header wordmark and Settings & About. Consoles seen before stay listed (greyed) while one is quiet or off.
import { h, icon, row, clear, skeletonRows } from './dom.js';
import { helpNote } from './kit.js';
import { openSheet } from './sheet.js';
import { get } from '../api.js';
import * as sse from '../sse.js';
import { t, tn, fmtAgo } from '../i18n.js';

const KEY = 'consoles.seen';
const FORGET = 30 * 86400; // a console not seen for a month leaves the list

const now = () => Date.now() / 1000;
const secs = (t) => (t > 1e12 ? t / 1000 : t) || 0; // last_seen: unix seconds (ms tolerated)

function remembered() {
  try { return JSON.parse(localStorage.getItem(KEY)) || {}; } catch { return {}; }
}

// The console that serves this page, so the first paint (before /consoles answers) already marks it.
function rememberedSelf() {
  try { return JSON.parse(localStorage.getItem(KEY + '.self')); } catch { return null; }
}

function remember(self, list) {
  const seen = remembered();
  for (const c of list) if (c && c.id) seen[c.id] = { ...c, last_seen: now() };
  for (const [id, c] of Object.entries(seen)) if (now() - secs(c.last_seen) > FORGET) delete seen[id];
  try {
    localStorage.setItem(KEY, JSON.stringify(seen));
    if (self) localStorage.setItem(KEY + '.self', JSON.stringify(self));
  } catch { /* private mode: list only what answers now */ }
  return seen;
}

// Peers come off the LAN: only plain http(s) links leave this page.
function safeUrl(u) {
  try { const x = new URL(u); return x.protocol === 'http:' || x.protocol === 'https:' ? x.href : null; } catch { return null; }
}

const MODELS = [[/^CFI-7/, 'PS5 Pro'], [/^CFI-2/, 'PS5 Slim'], [/^CFI-1/, 'PS5']];
const modelName = (m) => (MODELS.find(([re]) => re.test(m || '')) || [, m || 'PS5'])[1];

const ago = (s) => fmtAgo(now() - secs(s));

// The PS5 family from the model number: CFI-1xxx original, CFI-2xxx Slim, CFI-7xxx Pro (unknown -> original).
export const ps5Kind = (m) => (/^CFI-7/i.test(m || '') ? 'pro' : /^CFI-2/i.test(m || '') ? 'slim' : 'fat');

// Resolves to url once it loads (warming the cache), else to fallback: a model's art may not be shipped yet.
const probes = new Map();
export function artUrl(url, fallback) {
  if (!probes.has(url)) probes.set(url, new Promise((r) => { const i = new Image(); i.onload = () => r(true); i.onerror = () => r(false); i.src = url; }));
  return probes.get(url).then((ok) => (ok ? url : fallback));
}

// The console's own front (black with its white light in the dark theme, white in light).
function art(model) {
  const kind = ps5Kind(model);
  const img = (theme) => {
    const i = h('img', { class: 'ps5-' + theme, alt: '', decoding: 'async', draggable: 'false' });
    artUrl(`img/ps5-icon-${kind}-${theme}.svg`, `img/ps5-hero-${theme}.svg`).then((u) => { i.src = u; });
    return i;
  };
  return h('span', { class: 'pa ' + kind }, img('dark'), img('light'));
}

function consoleRow(c, kind, close) {
  const sub = [modelName(c.model), c.fw && t('consoles.fw', { fw: c.fw }), c.ver && 'HEN ' + c.ver].filter(Boolean).join(' · ');
  const where = c.host ? c.host + '.local' : c.ip || '';
  const state = kind === 'self' ? t('consoles.this') : kind === 'on' ? t('consoles.online') : t('consoles.last_seen', { ago: ago(c.last_seen) });
  const url = kind === 'self' ? null : safeUrl(c.url);
  const r = row({
    lead: art(c.model), t: c.name || where || 'PS5', s: sub,
    d: [state, where].filter(Boolean).join(' · '),
    cls: 'cs ' + kind,
    end: kind === 'self' ? icon('check', 'i ok') : [c.pin ? icon('lock', 'i pin') : null, icon('chev', 'i chev')],
    tap: kind === 'self' ? () => close() : url ? () => { r.classList.add('go'); location.href = url; } : null,
    attrs: kind === 'self' ? { 'aria-current': 'true' } : c.pin ? { title: t('consoles.pin') } : null,
  });
  return r;
}

function draw(box, data, close) {
  const self = data.self || rememberedSelf();
  const live = (data.items || []).filter((c) => c && c.id && (!self || c.id !== self.id));
  const liveIds = new Set(live.map((c) => c.id));
  const seen = data.fresh ? remember(self, live) : remembered();
  const quiet = Object.values(seen).filter((c) => (!self || c.id !== self.id) && !liveIds.has(c.id));
  const byName = (a, b) => String(a.name).localeCompare(String(b.name));
  const others = [...live.sort(byName).map((c) => [c, 'on']), ...quiet.sort((a, b) => secs(b.last_seen) - secs(a.last_seen)).map((c) => [c, 'off'])];

  const list = h('div', { class: 'list cons' }, self ? consoleRow(self, 'self', close) : null, others.map(([c, k]) => consoleRow(c, k, close)));
  const alone = !others.length;
  // Opened by IP: the name keeps a home-screen icon working when the router hands the PS5 a new address.
  const byIp = self && self.host && /^[\d.]+$|^\[/.test(location.hostname) && safeUrl(self.url);
  clear(box,
    list,
    data.failed || data.mdns === 'unavailable' ? h('p', { class: 'hint err cons-note', text: t('consoles.failed') }) : null,
    alone ? helpNote(...tn('consoles.alone')) : helpNote(t('consoles.tap')),
    byIp ? helpNote(...tn('consoles.by_ip', { link: h('a', { href: byIp, text: byIp.replace(/^https?:\/\//, '').replace(/\/$/, '') }) })) : null);
}

let open = false;

export async function openConsoles(anchor) {
  if (open) return;
  open = true;
  const box = h('div', { class: 'cons-box' });
  let closeFn = null;
  const close = () => closeFn && closeFn();
  if (rememberedSelf()) draw(box, { items: [] }, close);
  else box.append(skeletonRows(2, false));
  const load = async (q = '') => {
    try { draw(box, { ...(await get('/consoles' + q)), fresh: true }, close); }
    catch { draw(box, { failed: true }, close); }
  };
  // SSE `consoles` carries the same object as GET /consoles.
  const off = [sse.on('consoles', (d) => (d && d.self ? draw(box, { ...d, fresh: true }, close) : load())), sse.on('resync', () => load())];
  if (anchor) anchor.setAttribute('aria-expanded', 'true');
  await openSheet({ title: t('consoles.title'), body: box, onOpen: (c) => { closeFn = c; load('?refresh=1'); } });
  off.forEach((f) => f());
  if (anchor) anchor.setAttribute('aria-expanded', 'false');
  open = false;
}

// The header wordmark opens the switcher (a small chevron shows it does).
export function mountConsoleSwitch(brand) {
  brand.classList.add('pick');
  brand.setAttribute('aria-label', t('consoles.title'));
  brand.setAttribute('aria-haspopup', 'dialog');
  brand.setAttribute('aria-expanded', 'false');
  brand.addEventListener('click', (e) => { e.preventDefault(); openConsoles(brand); });
}

// Row for Settings & About.
export const consolesRow = () => row({ ic: 'tv', t: t('consoles.title'), s: t('consoles.row.sub'), tap: () => openConsoles(), end: icon('chev', 'i chev') });
