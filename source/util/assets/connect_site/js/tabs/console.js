// Console: the hero (power and update sheets), Now playing / Games, then Console, Customize, Overlay and Misc: the Shell Menu's
// own pages (console, home + system_look, overlays, controller/keyboard/debug) with the site's detail pages among them.
// Route: #/console, #/console/about (Settings & About: theme, this device, open-access state), #/console/apps (Games & apps),
// #/console/hardware (only when the Shell Menu is away), #/console/live, #/console/details (identifiers), #/console/hen (Lumen parts),
// #/console/sm/<page>/<page>... (a Shell Menu page, drawn by shellmenu.js like in its own tab),
// #/console/trophies[/<set id>] (Trophies), #/console/cheats[/<title id>] (Cheats),
// #/console/saves[/<user>/<title id>] (Save games).
import { h, icon, clear, row, fmtClock, copyText, errorState, skeletonRows } from '../ui/dom.js';
import { pageHead, heroCard, sectionLabel, helpNote, themeRow, languageRow, thumb } from '../ui/kit.js';
import { t, tn, fmtBytes, fmtNum, fmtPct } from '../i18n.js';
import { get, post, del, enc } from '../api.js';
import { store } from '../store.js';
import { on } from '../sse.js';
import { go } from '../router.js';
import { toast, toastErr } from '../ui/toast.js';
import { confirmSheet, openSheet } from '../ui/sheet.js';
import { withApproval, requestApproval } from '../ui/approve.js';
import { openInstall, isStandalone } from '../ui/install.js';
import { runJobRow } from '../ui/jobs.js';
import { appsView, appsRow } from './console/apps.js';
import { trophiesView, trophiesRow } from './console/trophies.js';
import { savesView, savesRow } from './console/saves.js';
import { cheatsView, cheatsRow } from './console/cheats.js';
import { memdbgView, memdbgRow } from './console/memdbg.js';
import { themesView, themesRow, themesEnter, themesLeave } from './console/themes.js'; /* Themes */
import { hero } from './console/hero.js';
import { consolesRow } from '../ui/consoles.js';
import { onPs5, fullView, setFullView } from '../ui/mode.js';
import { platformGlyph } from '../ui/platform.js';
import { gradeIcon } from '../ui/ps5icons.js';
import { shellView, shellRows, loadPages, cachedPage } from './shellmenu.js';

let root, stage, info = null, idTimer = 0, page = 'main', pageArg = '';
// Live rows in the detail sections; the six headline numbers live in the header (W1) on every tab.
let liveV = {};

function liveRow(key, ic, t, s) {
  liveV[key] = h('span', { class: 'v mono', text: '–' });
  return row({ ic, t, s, end: liveV[key] });
}

const setV = (key, text) => { if (liveV[key]) liveV[key].textContent = text; };

function paintLive(l) {
  if (!l) return;
  const deg = (c) => (c == null ? '–' : Math.round(c) + ' °C');
  const gb = (mb) => fmtNum(mb / 1024, { minimumFractionDigits: 1, maximumFractionDigits: 1 });
  setV('cpu', deg(l.cpu_temperature_c));
  setV('soc', deg(l.soc_temperature_c));
  setV('fan', l.fan_percent == null ? '–' : fmtPct(Math.round(l.fan_percent) / 100));
  if (l.memory_total_mb) setV('ram', t('console.live.ram.value', { used: gb(l.memory_used_mb), total: gb(l.memory_total_mb) }));
  if (l.storage_total_bytes) setV('disk', `${fmtBytes(l.storage_free_bytes)} / ${fmtBytes(l.storage_total_bytes)}`);
  setV('fps', l.shell_fps == null ? '–' : Math.round(l.shell_fps) + ' FPS');
}

const kvRow = (t, v, stack) => row({ t, cls: stack ? 'stack' : '', end: h('span', { class: 'v', title: String(v), text: String(v) }) });
const kv = (rows) => h('div', { class: 'list kv' }, rows.filter(([, v]) => v != null && v !== '').map(([k, v, stack]) => kvRow(k, v, stack)));

// Fades in once loaded (at once when cached, so a redraw does not flash); gone on error.
function fadeImg(cls, src, onErr) {
  const img = h('img', { class: cls, src, alt: '', decoding: 'async' });
  if (img.complete && img.naturalWidth) img.classList.add('on');
  else img.addEventListener('load', () => img.classList.add('on'), { once: true });
  img.addEventListener('error', () => { img.remove(); if (onErr) onErr(); }, { once: true });
  return img;
}

// Now playing: the game's own background art (pic1/pic0) fading into the card, the blurred icon when it has none;
// icon and the console's platform tag on top, name above the ID line, then one line of the game's trophies.
function gameCard(g) {
  const base = '/api/v1/apps/' + enc(g.title_id), src = base + '/icon';
  const nm = h('p', { class: 'nm', text: g.name || g.title_id });
  const idLine = (name) => [name && g.title_id, g.version && t('common.version', { version: g.version }).replace(' ', ' '), g.fps != null && Math.round(g.fps) + ' FPS'].filter(Boolean).join(' · ');
  const id = h('p', { class: 'id', text: idLine(g.name) });
  const tro = h('div', { class: 'gtro sk', 'aria-hidden': 'true' });
  const el = h('div', { class: 'gamecard art', role: 'button', tabindex: '0', 'aria-label': t('console.game.aria', { name: g.name || g.title_id }) },
    fadeImg('bg', src), fadeImg('pic', base + '/background', () => el.classList.remove('art')),
    h('div', { class: 'top' }, thumb(src, 'pad', 'lg'), g.platform ? platformGlyph(g.platform) : null), nm, id, tro);
  el.addEventListener('click', (e) => (e.target.closest('.gtro.tap') ? go('console', 'trophies', tro.dataset.set) : go('console', 'apps')));
  el.addEventListener('keydown', (e) => { if ((e.key === 'Enter' || e.key === ' ') && e.target === el) { e.preventDefault(); go('console', 'apps'); } });
  gameTrophies(g.title_id).then((s) => {
    if (!s) return tro.remove();
    if (!g.name && s.name) { nm.textContent = s.name; id.textContent = idLine(s.name); el.setAttribute('aria-label', t('console.game.aria', { name: s.name })); }
    paintTrophies(tro, s);
  });
  return el;
}

// The running game's trophy set (the list names each set's title id); read again at most once a minute while the page redraws.
const tcache = { tid: '', at: 0, job: null };
function gameTrophies(tid) {
  if (tcache.tid !== tid || Date.now() - tcache.at > 60000)
    Object.assign(tcache, { tid, at: Date.now(), job: get('/trophies').then((d) => (d.items || []).find((s) => s.title_id === tid) || null, () => null) });
  return tcache.job;
}

const GRADES = ['platinum', 'gold', 'silver', 'bronze'];
// One line: earned/total, the progress bar, earned per grade with the console's cups; a tap opens the set.
function paintTrophies(box, s) {
  const of = t('common.of', { done: s.earned.all, total: s.total.all });
  box.className = 'gtro tap';
  box.dataset.set = s.id;
  box.removeAttribute('aria-hidden');
  box.setAttribute('role', 'button');
  box.tabIndex = 0;
  box.title = t('trophies.title') + ': ' + of;
  box.setAttribute('aria-label', box.title);
  box.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); go('console', 'trophies', s.id); } });
  clear(box, icon('trophy'), h('span', { class: 'n mono', text: `${s.earned.all}/${s.total.all}` }),
    h('div', { class: 'meter' }, h('i', { style: { transform: `scaleX(${s.total.all ? s.earned.all / s.total.all : 0})` } })),
    GRADES.filter((g) => s.total[g]).map((g) => h('span', { class: 'gr ' + g, title: `${t('trophies.grade.' + g)} ${s.earned[g] || 0}/${s.total[g]}` },
      gradeIcon(g), h('span', { class: 'mono', text: String(s.earned[g] || 0) }))));
}

// Pills sit under the title, in the text column (not under the leading icon).
function partsRow(pills) {
  const r = row({ ic: 'activity', t: t('console.hen.parts') });
  r.querySelector('.tx').append(h('span', { style: { display: 'flex', flexWrap: 'wrap', gap: '.375rem', marginTop: '.5rem' } }, pills));
  return r;
}

// HEN parts that reported ready, the menu's frame rate, the version and its update (the hero's sheet).
function henBox(c) {
  const sv = c.services || {};
  const pill = (ok, label) => h('span', { class: 'pill' + (ok ? ' ok' : '') }, h('span', { class: 'dot' + (ok ? ' on' : '') }), label);
  return h('div', { class: 'list' },
    c.services ? partsRow(['daemon', 'toolbox', 'kstuff'].map((k) => pill(!!sv[k], t('hero.part.' + k)))) : null,
    liveRow('fps', 'gauge', t('console.live.fps'), t('console.live.fps.sub')),
    row({ ic: 'refresh', t: t('jobs.update.title'), s: t('console.hen.update.sub', { version: c.hen_version || '–' }), tap: () => runJobRow('id_update_check'), end: icon('chev', 'i chev') }));
}

const pausedNote = () => h('div', { class: 'list' }, row({ ic: 'tv', t: t('console.live.paused'), s: t('console.live.paused.sub') }));

// Live readings beyond the header's headline numbers.
const liveBox = () => h('div', { class: 'list' },
  liveRow('cpu', 'temp', t('live.cpu')), liveRow('soc', 'chip', t('console.live.soc')), liveRow('fan', 'fan', t('console.live.fan')),
  liveRow('ram', 'ram', t('console.live.ram')), liveRow('disk', 'disk', t('console.live.disk')), liveRow('fps', 'gauge', t('console.live.fps'), t('console.live.fps.sub')));

function hardware(c) {
  const ghz = (hz) => (hz ? fmtNum(hz / 1e9, { minimumFractionDigits: 2, maximumFractionDigits: 2 }) + ' GHz' : '');
  return kv([
    [t('console.hw.model'), c.model], ['SoC', c.soc], ['CPU', c.cpu_threads ? t('console.hw.cpu', { n: c.cpu_threads, ghz: ghz(c.cpu_frequency_hz) }) : null],
    [t('console.hw.disc'), c.disc_drive == null ? null : c.disc_drive ? t('common.yes') : t('console.hw.digital')], [t('console.hw.kernel'), c.kernel_build, true],
  ]);
}

// Identity: hidden until the PS5 says yes (or open access is on); values stay only in memory.
function identityBox() {
  const box = h('div');
  const locked = () => {
    clearInterval(idTimer);
    clear(box, h('div', { class: 'list' },
      row({ ic: 'lock', t: t('console.id.hidden'), s: t('console.id.hidden.sub') }),
      h('div', { class: 'row' }, h('button', { class: 'btn primary block', type: 'button', onclick: reveal }, icon('eye'), t('console.id.show')))));
  };
  const shown = (d) => {
    const session = store.get('session') || {};
    const deviceLeft = session.device ? Number(session.device_expires_in) || 0 : 0;
    const approvalLeft = Number(d.expires_in) || 0;
    const never = approvalLeft === 0 && (!session.device || deviceLeft === 0);
    let left = approvalLeft > 0 ? approvalLeft : deviceLeft;
    const cd = h('span', { class: 'mono' });
    const tick = () => { cd.textContent = fmtClock(left).replace(/^00:/, ''); if (left-- <= 0) locked(); };
    const meta = never ? h('span', { class: 's', text: t('console.devices.never') }) : h('span', { class: 's' }, ...tn('console.id.hides', { time: cd }));
    const val = (k, v) => (v ? row({ t: k, s: v, cls: 'copy', tap: async () => toast((await copyText(v)) ? t('console.id.copied', { what: k }) : t('common.copy_failed'), 'ok'), end: icon('copy', 'i chev') }) : null);
    clear(box, h('div', { class: 'list' },
      val(t('console.id.name'), d.system_name), val(t('console.id.serial'), d.serial), val('IDPS', d.idps), val('OpenPSID', d.open_psid), val(t('console.id.mac'), d.mac),
      val(t('console.id.user'), d.user_name), val(t('console.id.account'), d.account_id),
      h('div', { class: 'row' }, h('span', { class: 'tx' }, meta),
        h('button', { class: 'btn outline sm', type: 'button', onclick: locked }, icon('eyeoff'), t('console.id.hide')))));
    for (const s of box.querySelectorAll('.copy .s')) s.classList.add('mono');
    clearInterval(idTimer);
    if (never) return;
    tick();
    idTimer = setInterval(tick, 1000);
  };
  const reveal = async () => {
    try {
      shown(await get('/console/identity'));
    } catch (e) {
      if (e.code !== 'approval_required' && e.code !== 'approval_pending') return toastErr(e);
      if (await requestApproval(t('approve.reason.identity'))) {
        try { shown(await get('/console/identity')); } catch (e2) { toastErr(e2); }
      }
    }
  };
  locked();
  return box;
}

// console.power.<action>, .sub, .ok
const POWER = [['rest', 'moon'], ['restart_ui', 'refresh'], ['reboot', 'restart'], ['shutdown', 'power']].map(([action, ic]) =>
  ({ action, ic, t: t(`console.power.${action}`), s: t(`console.power.${action}.sub`), ok: t(`console.power.${action}.ok`) }));

// The hero's power button: the options in a sheet, then the same confirm and approval as before.
export async function powerSheet() {
  let closeFn;
  const list = h('div', { class: 'list' }, POWER.map((p) => row({ ic: p.ic, t: p.t, s: p.s, tap: () => closeFn(p), end: icon('chev', 'i chev') })));
  const p = await openSheet({ title: t('console.power.title'), body: list, onOpen: (c) => { closeFn = c; } });
  if (p) power(p);
}

async function power(p) {
  const ok = await confirmSheet({ title: t('console.power.confirm', { what: p.t }), text: t('console.power.confirm.text', { sub: p.s }), ok: p.ok, danger: true });
  if (!ok) return;
  try {
    await withApproval(() => post('/system/power', { action: p.action, confirm: true }));
    toast(p.action === 'restart_ui' ? t('console.power.restart_ui.toast') : t('console.power.toast'), 'ok');
  } catch (e) { toastErr(e); }
}

const section = (label, ...kids) => h('div', { class: 'section' }, sectionLabel(label), kids);
const ordered = (n, el) => { el.style.order = n; el.classList.add('o' + n); return el; }; // phone order across the desktop columns (.cmain); o<n> places it there
const headBtn = (ic, label, onclick) => h('button', { class: 'btn outline icon', type: 'button', 'aria-label': label, title: label, onclick }, icon(ic));
const heroActs = () => [headBtn('settings', t('console.about.title'), () => go('console', 'about')), headBtn('power', t('console.power.title'), powerSheet)];
const pageRow = (pg, ic, t, s) => row({ ic, t, s, tap: () => go('console', pg), end: icon('chev', 'i chev') });

// The Shell Menu pages behind the sections (loaded with /console, kept fresh by shellmenu.js on SSE).
const SM = ['root', 'console', 'home', 'system_look', 'overlays'];
const MISC = ['controller', 'keyboard', 'debug'];
// Rows that open no page get an icon from what they are (submenus use shellmenu.js PAGE_ICONS).
const rowIcon = (r) => (r.preview === 'switch' ? 'checkbox' : r.preview === 'font' ? 'file' : r.type === 'toggle' ? 'sliders' : r.type === 'colour' ? 'droplet' : 'tag');
const smRows = (pages, o) => shellRows(pages, { base: ['console', 'sm'], ic: rowIcon, ...o });
const hasPage = (page, target) => ((cachedPage(page) || {}).rows || []).some((r) => r.target === target);

// Console: the Shell Menu's console page (Information, Hidden apps, Power, Fan, Power indicator, Buzzer) with the site's
// own pages: Live readings and Console details right after Information (Hardware stands in while the Shell Menu is away).
function consoleRows() {
  const extra = [pageRow('live', 'temp', t('live.title'), t('console.live.row.sub')),
    pageRow('details', 'lock', t('console.id.title'), t('console.id.row.sub'))];
  const withInfo = hasPage('console', 'information');
  return smRows(['console'], { after: withInfo ? { information: extra } : {}, tail: [
    ...(withInfo ? [] : [pageRow('hardware', 'chip', t('console.hw.title'), t('console.hw.row.sub')), ...extra]),
    pageRow('hen', 'activity', 'Lumen', t('console.hen.row.sub')),
    pageRow('about', 'settings', t('console.about.title'), t('console.about.row.sub'))] });
}

function mainPage(c) {
  const sm = (n, label, pages, o = {}) => (pages.some(cachedPage) ? ordered(n, section(label, o.head || null, smRows(pages, o))) : null); /* Themes: o.head */
  return [
    hero(c, heroActs()),
    // Two columns on wide screens; on phones the sections run Games, Console, Customize, Overlay, Misc.
    h('div', { class: 'grid2 cmain' },
      h('div', null,
        ordered(1, section(c.game ? t('console.now_playing') : t('console.games'), c.game ? gameCard(c.game) : null, h('div', { class: 'list' }, appsRow(), trophiesRow(), cheatsRow(), memdbgRow(), savesRow()))),
        /* Themes: its own row first; the Shell Menu's themes row stays in the Shell Menu tab */
        ordered(3, section(t('console.customize'), h('div', { class: 'list' }, themesRow()),
          ['home', 'system_look'].some(cachedPage) ? smRows(['home', 'system_look'], { pick: (r) => r.target !== 'themes' }) : null))),
      h('div', null,
        ordered(2, section(t('tab.console'), consoleRows())),
        sm(4, t('console.overlay'), ['overlays']),
        hasPage('root', 'keyboard') || hasPage('root', 'controller') ? sm(5, t('console.misc'), ['root'], { pick: (r) => MISC.includes(r.target) }) : null)),
  ];
}

// Under the Shell Menu's Information page: what only this page knows.
const infoExtra = () => (info ? kv([['SoC', info.soc], [t('console.this_page'), location.host]]) : null);
const smView = shellView({ base: ['console', 'sm'], home: ['console'], label: t('tab.console'), extra: { information: infoExtra } });

// Detail pages: crumb back to Console, the title, the old section's rows.
const INFO = {
  hardware: [t('console.hw.title'), hardware],
  live: [t('live.title'), (c) => (c.live || store.get('live') ? liveBox() : pausedNote())],
  details: [t('console.id.title'), identityBox],
  hen: ['Lumen', henBox],
};

const crumb = () => h('div', { class: 'crumb' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: () => go('console'), 'aria-label': t('common.back') }, icon('back'), t('tab.console')));

function infoPage(c) {
  const [title, body] = INFO[page];
  return [crumb(), pageHead({ title }), body(c)];
}

// --- Settings & About -------------------------------------------------------

function devicePart(hl, s) {
  return h('div', { class: 'list' },
    themeRow(),
    languageRow(),
    onPs5 ? row({ ic: 'layers', t: t('mode.full'), s: t('mode.full.sub'), tap: () => setFullView(!fullView),
      end: h('span', { class: 'v', text: t(fullView ? 'common.on' : 'common.off') }) }) : null,
    isStandalone() ? null : row({ ic: 'phone', t: t('install.title'), s: t('install.row.sub'), tap: openInstall, end: icon('chev', 'i chev') }),
    hl.pin && s.authed ? row({ ic: 'logout', t: t('console.about.lock'), s: t('console.about.lock.sub'), end: icon('chev', 'i chev'), tap: async () => {
      try { await del('/session'); } catch { /* the lock shows anyway */ }
      store.set('locked', true);
    } }) : null);
}

const deviceExpiry = (seconds) => Number(seconds) > 0
  ? t('console.devices.until', { date: new Date(Date.now() + Number(seconds) * 1000).toLocaleDateString(undefined, { year: 'numeric', month: 'short', day: 'numeric' }) })
  : t('console.devices.never');

function deviceList() {
  const box = h('div');

  async function refreshSession() {
    try { store.set('session', await get('/session')); } catch {}
  }

  async function paint() {
    let data;
    try { data = await get('/devices'); } catch (e) { clear(box, errorState(e, paint)); return; }
    const s = store.get('session') || {};
    const items = (data && data.items) || [];
    const rows = [];
    if (s.device) {
      rows.push(row({ ic: 'phone', t: s.device_label || t('console.devices.browser'), s: deviceExpiry(s.device_expires_in),
        end: h('button', { class: 'btn outline sm', type: 'button', onclick: forget }, t('console.devices.forget')) }));
    } else {
      rows.push(row({ ic: 'phone', t: t('console.devices.not_paired'), s: t('console.devices.not_paired.sub') }));
    }
    for (const d of items) {
      const label = d.label || t('console.devices.browser');
      const end = [
        d.current ? h('span', { class: 'badge', text: t('console.devices.current') }) : null,
        h('button', { class: 'btn outline sm', type: 'button', onclick: () => revoke(d, label) }, t('console.devices.revoke')),
      ];
      rows.push(row({ ic: 'phone', t: label, s: `${d.ip || '–'} · ${deviceExpiry(d.expires_in)}`, end }));
    }
    if (items.length) rows.push(h('div', { class: 'row' }, h('button', { class: 'btn danger-o block', type: 'button', onclick: revokeAll }, t('console.devices.revoke_all'))));
    clear(box, h('div', { class: 'list' }, rows));
  }

  async function forget() {
    if (!(await confirmSheet({ title: t('console.devices.forget'), text: t('console.devices.forget.confirm'), ok: t('console.devices.forget'), danger: true }))) return;
    try { await del('/device'); await refreshSession(); toast(t('console.devices.forgotten'), 'ok'); } catch (e) { toastErr(e); }
    paint();
  }

  async function revoke(d, label) {
    if (!(await confirmSheet({ title: t('console.devices.revoke'), text: t('console.devices.revoke.confirm', { label }), ok: t('console.devices.revoke'), danger: true }))) return;
    try { await del('/devices/' + enc(d.id)); await refreshSession(); toast(t('console.devices.revoked'), 'ok'); } catch (e) { toastErr(e); }
    paint();
  }

  async function revokeAll() {
    if (!(await confirmSheet({ title: t('console.devices.revoke_all'), text: t('console.devices.revoke_all.confirm'), ok: t('console.devices.revoke_all'), danger: true }))) return;
    try { await del('/devices'); await refreshSession(); toast(t('console.devices.revoked_all'), 'ok'); } catch (e) { toastErr(e); }
    paint();
  }

  paint();
  return box;
}

function accessPart(hl, s) {
  const open = !!(hl.trust_all || s.trust_all);
  return [
    h('div', { class: 'list' },
      row({ ic: hl.pin ? 'lock' : 'unlock', t: t('pin.field'), s: hl.pin ? t('console.about.pin.on') : t('console.about.pin.off') }),
      row({ ic: open ? 'alert' : 'tv', t: t('console.about.approval'), s: open ? t('console.about.approval.off') : t('console.about.approval.on'),
        end: open ? h('span', { class: 'badge warn', text: t('console.about.open') }) : null })),
    helpNote(...tn('console.about.change')),
  ];
}

function aboutPage(c) {
  const hl = store.get('health') || {}, s = store.get('session') || {};
  const open = !!(hl.trust_all || s.trust_all);
  return [
    crumb(),
    pageHead({ title: t('console.about.title') }),
    heroCard({ art: h('img', { class: 'logo', src: 'icons/icon-512.png', alt: '', decoding: 'async' }), title: 'Lumen ' + (c.hen_version || hl.version || ''), text: t('console.about.text') }),
    open ? h('p', { style: { margin: '.75rem .25rem 0' } }, h('span', { class: 'badge warn' }, icon('unlock'), t('console.about.open'))) : null,
    section(t('console.about.consoles'), h('div', { class: 'list' }, consolesRow())),
    section(t('console.about.device'), devicePart(hl, s)),
    section(t('console.devices.title'), deviceList()),
    section(t('console.about.access'), accessPart(hl, s)),
    section(t('console.about.about'), kv([[t('console.hw.model'), c.model], [t('console.about.firmware'), c.firmware], ['Lumen', c.hen_version || hl.version],
      [t('console.about.address'), (c.ip || location.hostname) + (location.port ? ':' + location.port : '')], ['API', hl.api != null ? 'v' + hl.api : null]])),
  ];
}

// --- load / route -------------------------------------------------------------

function draw(dir) {
  if (!info) return;
  liveV = {};
  const pg = h('div', { class: 'pg' + (dir === 'back' ? ' back' : '') }, page === 'about' ? aboutPage(info) : page === 'apps' ? appsView() : page === 'trophies' ? trophiesView(pageArg) : page === 'cheats' ? cheatsView(pageArg) : page === 'memdbg' ? memdbgView() : page === 'themes' ? themesView(pageArg) : page === 'saves' ? savesView(pageArg) : page === 'sm' ? smView.nodes : INFO[page] ? infoPage(info) : mainPage(info));
  if (dir === 'none') pg.style.animation = 'none';
  clear(stage, pg);
  paintLive(store.get('live') || info.live);
}

function skeleton() {
  return h('div', { class: 'pg' }, hero(null, heroActs()), skeletonRows(5, false)); // the hero keeps its size and look while /console loads
}

let loading = false;
async function load(dir = 'none') {
  if (loading) return;
  loading = true;
  if (!info) clear(stage, skeleton());
  try {
    [info] = await Promise.all([get('/console'), loadPages(SM.filter((p) => !cachedPage(p)))]); // Shell Menu pages once; SSE keeps them fresh
  } catch (e) {
    if (!info) clear(stage, errorState(e, () => load()));
    return;
  } finally { loading = false; }
  draw(dir);
}

// Open access can change on the TV at any time: read it fresh when Settings & About opens.
async function refreshHealth() {
  try { store.set('health', await get('/health')); if (page === 'about') draw('none'); } catch { /* keep the last value */ }
}

export default {
  id: 'console', icon: 'gauge',
  mount(el) {
    root = el;
    stage = h('div', { class: 'stage' });
    el.append(stage);
    store.on('live', (l) => { if (l && info && page === 'live' && !liveV.cpu) draw('none'); else paintLive(l); }); // readings came back: draw the rows
    on('resync', () => { if (root.classList.contains('on')) load(); });
    on('changed', (d) => { if (d.domain === 'console' || d.domain === 'game') load(); });
    load();
  },
  route(rest, dir) {
    const next = rest[0] === 'about' || rest[0] === 'apps' || rest[0] === 'trophies' || rest[0] === 'cheats' || rest[0] === 'memdbg' || rest[0] === 'themes' || rest[0] === 'saves' || (rest[0] === 'sm' && rest[1]) || Object.hasOwn(INFO, rest[0] || '') ? rest[0] : 'main';
    const arg = next === 'trophies' || next === 'cheats' ? rest[1] || '' : next === 'saves' ? rest.slice(1, 3).join('/') : next === 'sm' || next === 'themes' ? rest.slice(1).join('/') : '';
    if (next === 'themes') themesEnter(); else themesLeave(); /* Themes: the disclaimer once per entry */
    if (next === 'sm') smView.show(rest.slice(1), dir); // draws into its own nodes, wherever they are
    if (next !== page || arg !== pageArg) { page = next; pageArg = arg; draw(dir === 'tab' ? 'none' : dir); }
    if (page === 'about') refreshHealth();
    else if (info) get('/console').then((c) => { const id = (x) => x.game && x.game.title_id; if (id(c) !== id(info)) { info = c; draw('none'); } }).catch(() => {}); // fps alone does not redraw
  },
  leave() { themesLeave(); }, /* Themes */
};
