// Console hero: the user's Home look (video, picture, particles from the Shell Menu) behind the drawn PS5,
// the signed-in account on the console's core, then Lumen's version and the model line.
// Built once and moved between redraws of the page, so the video keeps playing and nothing flashes.
// Account and console name are identity: shown only when the console said yes (GET /console/account 403s otherwise).
import { h, icon, clear } from '../../ui/dom.js';
import { get, put } from '../../api.js';
import { on } from '../../sse.js';
import { store } from '../../store.js';
import { openSheet } from '../../ui/sheet.js';
import { helpNote } from '../../ui/kit.js';
import { toast, toastErr } from '../../ui/toast.js';
import { withApproval, requestApproval } from '../../ui/approve.js';
import { bigUploadCard } from '../payloads/bigupload.js';
import { ps5Kind, artUrl } from '../../ui/consoles.js';
import { particles } from './particles.js';
import { backgroundSheet } from './bgsheet.js';
import { mountLiveStrip } from '../../ui/livestrip.js';
import { runJobRow } from '../../ui/jobs.js';
import { t } from '../../i18n.js';

const SVG = 'http://www.w3.org/2000/svg';
const PENCIL = 'M160-120q-17 0-28.5-11.5T120-160v-97q0-16 6-30.5t17-25.5l505-504q12-11 26.5-17t30.5-6q16 0 31 6t26 18l55 56q12 11 17.5 26t5.5 30q0 16-5.5 30.5T817-647L313-143q-11 11-25.5 17t-30.5 6h-97Zm544-528 56-56-56-56-56 56 56 56Z';
const AVATAR = { exts: ['gif', 'webp', 'png', 'jpg', 'jpeg'], max: 8 * 1024 * 1024, folder: '/data/lumen/ShellUI/avatars' }; // util/include/connect/media_rules.hpp
const reduced = matchMedia('(prefers-reduced-motion: reduce)');

const view = { el: null, parts: null, look: null, mediaKey: '', account: undefined, relock: 0, checking: false, checkTimer: 0, shown: false, kind: '' };

function svgEl(viewBox, inner, cls) {
  const s = document.createElementNS(SVG, 'svg');
  s.setAttribute('viewBox', viewBox);
  s.setAttribute('aria-hidden', 'true');
  if (cls) s.setAttribute('class', cls);
  s.innerHTML = inner;
  return s;
}
// Neutral profile silhouette: the picture itself, not an icon on a disc.
const silhouette = () => svgEl('0 0 100 100', '<circle cx="50" cy="39" r="17"/><path d="M14 100c2-21 17-33 36-33s34 12 36 33Z"/>', 'sil');

// --- background: video / picture --------------------------------------------------------------------

function swapMedia(b) {
  const { bg } = view.parts;
  for (const old of bg.querySelectorAll('.m')) {
    old.classList.remove('on');
    if (old.pause) old.pause();
    setTimeout(() => old.remove(), 800);
  }
  if (!b) return;
  let m;
  if (b.kind === 'video') {
    m = document.createElement('video');
    m.className = 'm';
    m.muted = m.defaultMuted = true; // muted + playsinline: allowed to autoplay on phones
    m.loop = true;
    m.playsInline = true;
    m.setAttribute('playsinline', '');
    m.setAttribute('muted', '');
    m.preload = 'auto';
    m.disablePictureInPicture = true;
    m.addEventListener(reduced.matches ? 'loadeddata' : 'playing', () => m.classList.add('on'), { once: true });
    m.addEventListener('loadeddata', () => m.classList.add('on'), { once: true }); // shows the first frame if autoplay is refused
    m.src = b.url;
  } else {
    m = h('img', { class: 'm', alt: '', decoding: 'async', src: b.url });
    if (m.complete && m.naturalWidth) m.classList.add('on');
    else m.addEventListener('load', () => m.classList.add('on'), { once: true });
  }
  m.addEventListener('error', () => { if (view.mediaKey === b.kind + b.url) { m.remove(); setLook(false); } }, { once: true });
  bg.prepend(m);
  playPause();
}

// --- visibility: animate only while the hero is on screen, the tab visible and motion allowed ---------------

function playPause() {
  const v = view.parts && view.parts.bg.querySelector('video.m') // the newest; old ones fading out are paused;
  if (v) {
    if (view.shown && !document.hidden && !reduced.matches) v.play().catch(() => { /* refused: the first frame stays */ });
    else v.pause();
  }
  view.pt.play(view.shown && !document.hidden && !reduced.matches); // Home's particles (particles.js); a still frame otherwise
  view.el.classList.toggle('run', view.shown && !document.hidden); // the PS5's light breathes and glints only while seen
}

// --- the PS5 itself: this console's model (img/ps5-<kind>-<theme>.svg + its light strip -led.svg) ---------------
// The generic picture in the CSS stays until both theme files of a model exist.

function setArt(kind) {
  if (!kind || view.kind === kind) return;
  view.kind = kind;
  try { localStorage.setItem('ps5.kind', kind); } catch { /* private mode: the generic PS5 shows until /console answers */ }
  const abs = (t) => new URL(`img/ps5-${kind}-${t}.svg`, document.baseURI).href; // url() set from JS: no stylesheet to resolve against
  const photo = new URL(`img/ps5-${kind}.webp`, document.baseURI).href; // a real photo, both themes, no light strip
  artUrl(photo, '').then((p) => (p ? [p, p, ''] : Promise.all(['dark', 'light', 'led'].map((t) => artUrl(abs(t), ''))))).then(([d, l, led]) => {
    if (view.kind !== kind) return;
    const st = view.parts.art.style;
    const set = (k, u) => (u ? st.setProperty(k, `url("${u}")`) : st.removeProperty(k));
    set('--art-d', d && l && d);
    set('--art-l', d && l && l);
    set('--art-led', d && l && led);
    if (d && l) view.parts.art.dataset.kind = kind; else delete view.parts.art.dataset.kind;
  });
}

// --- look ------------------------------------------------------------------------------------------

function setLook(l) {
  view.look = l || null;
  const b = l && l.background;
  const media = b && (b.kind === 'video' || b.kind === 'picture') && b.url ? b : null;
  const key = media ? media.kind + media.url : '';
  if (key !== view.mediaKey) { view.mediaKey = key; swapMedia(media); }
  const pt = view.pt.set(l && l.particles);
  view.parts.bg.classList.toggle('pt', pt);
  view.el.classList.toggle('media', !!media);
  view.el.classList.toggle('look', !!media || pt); // the drawn dust steps aside for the user's own look
}

async function loadLook() {
  try { setLook(await get('/console/look')); } catch { /* keep what is shown; the plain PS5 otherwise */ }
}

// --- account ---------------------------------------------------------------------------------------

function avatarImg(url) {
  const img = h('img', { class: 'pic', alt: '', decoding: 'async', src: url });
  const shown = () => {
    img.classList.add('on');
    for (const o of view.parts.av.querySelectorAll('.pic, .sil')) if (o !== img) setTimeout(() => o.remove(), 300); // crossfade, no gap
    view.parts.av.classList.remove('sk');
  };
  if (img.complete && img.naturalWidth) shown();
  else img.addEventListener('load', shown, { once: true });
  img.addEventListener('error', () => { img.remove(); if (!view.parts.av.querySelector('.pic.on, .sil')) neutralAvatar(); }, { once: true });
  return img;
}

function neutralAvatar() {
  const { av } = view.parts;
  av.classList.remove('sk');
  for (const o of av.querySelectorAll('.pic, .sil')) o.remove();
  av.prepend(silhouette());
}

function setAccount(a, why) {
  const { av, edit, nm, sys, who } = view.parts;
  view.account = a;
  clearTimeout(view.relock);
  who.classList.remove('wait');
  if (a) {
    nm.textContent = a.name || t('hero.user');
    sys.textContent = a.system_name || '';
    clear(who, nm, sys);
    edit.hidden = false;
    const cur = av.querySelector('.pic.on');
    if (!a.avatar_url) neutralAvatar(); // no picture on the console
    else if (!cur || cur.getAttribute('src') !== a.avatar_url) av.prepend(avatarImg(a.avatar_url));
    av.setAttribute('aria-label', t('hero.avatar.of', { name: a.name || t('hero.user') }));
    scheduleRelock();
    return;
  }
  edit.hidden = true;
  av.removeAttribute('aria-label');
  neutralAvatar();
  // locked: the approval flow; offline: nothing to ask for, the lines just stay reserved
  clear(who, why === 'locked'
    ? h('button', { class: 'btn outline sm', type: 'button', onclick: showAccount }, icon('eye'), t('hero.account.show'))
    : h('p', { class: 'hsys', text: why === 'off' ? t('hero.account.off') : '' }));
}

// The console's approval lasts a while; ask again when it runs out so names do not linger on this device.
async function scheduleRelock() {
  try {
    const s = await get('/session');
    store.set('session', s);
    if (s.device || s.trust_all) return;
    if (s.approval_expires_in > 0) view.relock = setTimeout(loadAccount, (s.approval_expires_in + 1) * 1000);
  } catch { /* the next load decides */ }
}

let accountReq = null;
function loadAccount() {
  if (!accountReq) {
    accountReq = get('/console/account').then((a) => setAccount(a), (e) => {
      if (e.code === 'approval_required' || e.code === 'approval_pending' || e.status === 403) setAccount(null, 'locked');
      else if (view.account === undefined || view.account) setAccount(null, 'off');
    }).finally(() => { accountReq = null; });
  }
  return accountReq;
}

async function showAccount() {
  if (await requestApproval(t('approve.reason.account'))) loadAccount();
}

// --- avatar sheet: the Shell Menu's choices, upload a picture or GIF ------------------------------------

// {current, items:[{id, name, url|null, animated?}]}; the PS5 picture is id "default".
function listOf(r) {
  const items = (r && r.items) || [];
  for (const x of items) x.current = x.id === r.current;
  return items;
}

async function editAvatar() {
  let items;
  try { items = listOf(await get('/console/account/avatars')); } catch (e) { return toastErr(e); }
  const grid = h('div', { class: 'avgrid', role: 'radiogroup', 'aria-label': t('hero.avatar.list') });
  let busy = false;
  const choose = async (it) => {
    if (busy || it.current) return;
    busy = true;
    grid.setAttribute('aria-busy', 'true');
    try {
      const a = await withApproval(() => put('/console/account/avatar', { id: it.id }), t('approve.reason.change'));
      for (const x of items) x.current = x === it;
      paintGrid();
      toast(t('hero.avatar.changed'), 'ok');
      if (a && 'avatar_url' in a) setAccount(a); else loadAccount();
    } catch (e) {
      toastErr(e);
      if (e.code === 'not_found') try { items = listOf(await get('/console/account/avatars')); paintGrid(); } catch { /* keep the grid */ }
    } finally { busy = false; grid.removeAttribute('aria-busy'); }
  };
  const tile = (it) => {
    const img = it.url ? h('img', { alt: '', loading: 'lazy', decoding: 'async', src: it.url }) : silhouette();
    const pic = h('span', { class: 'pic' + (it.url ? ' sk' : '') }, img);
    if (!it.url || (img.complete && img.naturalWidth)) pic.classList.remove('sk');
    else img.addEventListener('load', () => pic.classList.remove('sk'), { once: true });
    img.addEventListener('error', () => { pic.classList.remove('sk'); img.replaceWith(silhouette()); }, { once: true });
    return h('button', { type: 'button', class: 'avt' + (it.current ? ' on' : ''), role: 'radio', 'aria-checked': String(!!it.current), onclick: () => choose(it) },
      pic, h('span', { class: 'nm', text: it.name || it.id }));
  };
  const paintGrid = () => clear(grid, items.map(tile));
  paintGrid();
  const up = {
    key: 'hero-avatar', ic: 'upload', title: t('hero.avatar.upload'), exts: AVATAR.exts, accept: AVATAR.exts.map((e) => '.' + e).join(','),
    tip: () => t('upload.tip.types', { types: 'GIF, WEBP, PNG, JPG', size: '8 ' + t('units.MB') }), path: '/shellmenu/media/avatar',
    reason: t('approve.reason.save_files'),
    free: () => null, exists: () => false,
    check: async (file) => (file.size > AVATAR.max ? t('upload.max', { size: '8 ' + t('units.MB') }) : ''),
    after: async (item) => { // the new file shows in the list: put it on at once
      try { items = listOf(await get('/console/account/avatars')); } catch { return; }
      paintGrid();
      const it = item && items.find((x) => x.id === item.name || x.name === item.name);
      if (it) choose(it);
    },
  };
  return openSheet({ title: t('hero.avatar.title'), text: t('hero.avatar.text'),
    body: h('div', { class: 'avsheet' }, grid, bigUploadCard(up), helpNote(t('upload.saved_in.avatar', { folder: AVATAR.folder }))) });
}

// --- update check --------------------------------------------------------------------------------

function setChecking(on) {
  view.checking = on;
  clearTimeout(view.checkTimer);
  if (on) view.checkTimer = setTimeout(() => setChecking(false), 30000); // the card has the answer; never spin forever
  const b = view.parts.rf;
  b.classList.toggle('spin', on);
  b.setAttribute('aria-busy', String(on));
}

// The same sheet as Toolbox > update: check, Download with progress, Restart (js/ui/jobs.js).
async function checkUpdate() {
  if (view.checking) return;
  setChecking(true);
  if (!(await runJobRow('id_update_check'))) setChecking(false);
}

// --- meta: model · firmware · IP, then the HEN parts as dots ------------------------------------------------

const PARTS = ['daemon', 'toolbox', 'kstuff']; // hero.part.<k>

function paintParts(services) {
  clear(view.parts.parts, services ? PARTS.map((k) => {
    const l = t('hero.part.' + k), st = t(services[k] ? 'hero.part.running' : 'hero.part.stopped', { part: l });
    return h('span', { class: 'hp' + (services[k] ? ' on' : ''), title: st }, h('i', { class: 'dot' + (services[k] ? ' on' : '') }), l, h('span', { class: 'sr', text: ' · ' + st }));
  }) : null);
}

// --- build ------------------------------------------------------------------------------------------

function build() {
  const bg = h('div', { class: 'hbg', 'aria-hidden': 'true' });
  view.pt = particles(bg);
  const edit = h('button', { class: 'haved', type: 'button', 'aria-label': t('hero.avatar.change'), title: t('hero.avatar.change'), hidden: true, onclick: editAvatar },
    svgEl('0 -960 960 960', `<path d="${PENCIL}"/>`, 'i'));
  const av = h('div', { class: 'hav sk', role: 'img' }, edit);
  const nm = h('p', { class: 'hnm' }), sys = h('p', { class: 'hsys' });
  const who = h('div', { class: 'hwho wait' }, h('span', { class: 'sk hl1' }), h('span', { class: 'sk hl2' }));
  const verT = h('span', { class: 'sk hl3' });
  const rf = h('button', { class: 'hrf', type: 'button', 'aria-label': t('jobs.update.check'), title: t('jobs.update.check'), onclick: checkUpdate }, icon('refresh'));
  const meta = h('p', { class: 'hmeta' });
  const parts = h('p', { class: 'hparts' });
  const live = h('div', { class: 'hstats chst', role: 'group', 'aria-label': t('live.title') }); // desktop only (layout.css)
  mountLiveStrip(live);
  const acts = h('div', { class: 'acts' });
  const art = h('div', { class: 'hart', 'aria-hidden': 'true' }, h('i', { class: 'hled' }), h('i', { class: 'hsw' }));
  // the look behind the PS5: the Shell Menu's Home background rows in a sheet (bgsheet.js)
  const bged = h('button', { class: 'haved hbged', type: 'button', 'aria-label': t('hero.bg.change'), title: t('hero.bg.change'), onclick: backgroundSheet },
    svgEl('0 -960 960 960', `<path d="${PENCIL}"/>`, 'i'));
  view.el = h('section', { class: 'chero', 'aria-label': t('hero.aria') },
    bg, art, bged, acts,
    h('h1', { class: 'sr', text: 'PlayStation 5' }),
    h('div', { class: 'hcol' }, av, who, h('div', { class: 'hver' }, verT, rf), meta, parts, live));
  view.parts = { bg, art, av, edit, nm, sys, who, verT, rf, meta, parts, acts };

  // While this row is seen below the navbar, the navbar's own copy of the readings steps aside (layout.css .hero-stats).
  new IntersectionObserver((es) => document.documentElement.classList.toggle('hero-stats', es[es.length - 1].isIntersecting),
    { rootMargin: `-${Math.round(3.5 * parseFloat(getComputedStyle(document.documentElement).fontSize))}px 0px 0px 0px` }).observe(live); // the navbar is 3.5rem tall
  new IntersectionObserver((es) => { view.shown = es[es.length - 1].isIntersecting; playPause(); }).observe(view.el);
  document.addEventListener('visibilitychange', playPause);
  reduced.addEventListener('change', playPause);

  on('look', (d) => (d && d.background ? setLook(d) : loadLook()));
  on('account', () => loadAccount());
  on('approval', (d) => { if (d.state === 'allowed') loadAccount(); });
  on('update', (d) => { if (view.checking && (!d || d.state !== 'running' || ['download', 'verify', 'save'].includes(d.phase))) setChecking(false); }); // spins while checking only
  on('resync', () => { loadLook(); loadAccount(); });
  store.on('shellui', (up) => { if (up && view.account === null) loadAccount(); });
  loadLook();
  loadAccount();
  try { setArt(localStorage.getItem('ps5.kind')); } catch { /* see setArt */ } // this origin is one console: no swap on later visits
}

// c = GET /console (null while it loads); acts = the buttons at the top right.
export function hero(c, acts) {
  if (!view.el) build();
  const { verT, meta } = view.parts;
  clear(view.parts.acts, acts || null);
  if (c) {
    setArt(ps5Kind(c.model));
    verT.className = '';
    verT.textContent = 'Lumen ' + (c.hen_version || '');
    meta.textContent = [c.model, c.firmware && t('hero.firmware', { fw: c.firmware }).replace(' ', '\u00a0'), c.ip || location.hostname].filter(Boolean).join(' · ');
    paintParts(c.services);
  }
  return view.el;
}
