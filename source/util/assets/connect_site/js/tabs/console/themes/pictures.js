/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Pictures (themes contract r2 7.5): the personal covers library, shared by every theme (/data/AniketosHEN/covers). Zhi's
// Pictures tab (showTiles, drawTiles, ctFormats, ctBlock, kChoose, kDelete, cropRect, stillPng, sgClean, sg*, mb*) in our
// look: pick a game, then a format (tile 1:1, background 16:9; vertical 2:3, Steam 92:43 and logo are kept for later),
// see its pictures, choose the one used (or the game's own art), upload one (cut to the format here), delete;
// SteamGridDB grids/heroes/logos are downloaded by the console straight into the library (adding a video to a still and
// motionbgs live backgrounds are ported but hidden until Home plays video, see HOME_PLAYS_VIDEO). Choices go into the layout (saved by the Save bar).
import { h, icon, clear, empty, skeletonRows, row } from '../../../ui/dom.js';
import { helpNote, segmented } from '../../../ui/kit.js';
import { openSheet, confirmSheet, promptSheet } from '../../../ui/sheet.js';
import { toast, toastErr } from '../../../ui/toast.js';
import { t, fmtBytes } from '../../../i18n.js';
import { get, put, post, del, enc } from '../../../api.js';
import { coverUrl, appIconUrl, proxied, sendFile, waitJob } from './common.js';
import { ed, valueOf, editLayout, loadLayout, loadGames, loadCovers, notify, watch } from './state.js';
import { fieldList } from './fields.js';
import { coverPics, coverShown, chooseCover, forgetCover, nextCoverN, TITLE_RE } from './layoutdata.js';

// Zhi's CT_FMT / CT_OUT: the five formats, their shapes and the size a cut is saved at.
const FMT = {
  '1x1': { w: 1024, h: 1024, role: 'row', ext: 'png' },
  '16x9': { w: 1920, h: 1080, role: 'background', ext: 'jpg' },
  '2x3': { w: 600, h: 900, role: '', ext: 'png' },
  '92x43': { w: 920, h: 430, role: '', ext: 'png' },
  logo: { w: 0, h: 0, role: '', ext: 'png' },
};
const ORDER = ['1x1', '16x9', '2x3', '92x43', 'logo'];
// ★ shortcut: Home shows only still pictures, so the video parts (an MP4 next to a still, motionbgs downloads) stay
// hidden; switch this on once Home plays them.
const HOME_PLAYS_VIDEO = false;
const P = { sel: null, fmt: '1x1', space: 'game', q: '', sg: null, anim: false };

const files = () => ((ed.covers && ed.covers.files) || []).map((x) => x.name);
const stamp = (name) => { const x = ((ed.covers && ed.covers.files) || []).find((f) => f.name === name); return x ? x.modified : 0; };
const fmtLabel = (f) => t('themes.pic.fmt.' + f);
const ratio = (f) => (FMT[f].w ? FMT[f].w / FMT[f].h : 0);

// --- the cutter (Zhi's cropRect/stillPng): drag to move, slider to zoom, saved at the format's size ---------------------------

function loadMedia(file) {
  const url = URL.createObjectURL(file);
  if (/^video\//.test(file.type) || /\.(mp4|m4v|webm|mov)$/i.test(file.name)) {
    return new Promise((ok, no) => {
      const v = h('video', { src: url, muted: true, playsInline: true, preload: 'auto' });
      v.addEventListener('loadeddata', () => { v.currentTime = Math.min(0.5, (v.duration || 1) / 3); }, { once: true });
      v.addEventListener('seeked', () => ok({ el: v, w: v.videoWidth, h: v.videoHeight, video: true }), { once: true });
      v.addEventListener('error', () => no(new Error(t('themes.pic.cant_read'))), { once: true });
    });
  }
  return new Promise((ok, no) => {
    const im = new Image();
    im.onload = () => ok({ el: im, w: im.naturalWidth, h: im.naturalHeight, video: false });
    im.onerror = () => no(new Error(t('themes.pic.cant_read')));
    im.src = url;
  });
}
export function cropRect(m, r, c) {
  let cw, ch;
  if (m.w / m.h > r) { ch = m.h; cw = ch * r; } else { cw = m.w; ch = cw / r; }
  const z = Math.max(1, c.zoom || 1);
  cw /= z; ch /= z;
  return { x: (c.px == null ? 0.5 : c.px) * (m.w - cw), y: (c.py == null ? 0.5 : c.py) * (m.h - ch), w: cw, h: ch };
}
const blobOf = (cv, type, q) => new Promise((ok, no) => cv.toBlob((b) => (b ? ok(b) : no(new Error('canvas'))), type, q));

// -> a still Blob cut to fmt (a logo keeps its shape), or undefined when cancelled.
async function cutter(file, fmt) {
  const m = await loadMedia(file);
  const r = ratio(fmt) || m.w / m.h;
  const c = { zoom: 1, px: 0.5, py: 0.5 };
  const view = h('canvas', { class: 'zt-cut', width: 640, height: Math.round(640 / r) });
  const ctx = view.getContext('2d');
  const draw = () => {
    const cr = cropRect(m, r, c);
    ctx.clearRect(0, 0, view.width, view.height);
    ctx.drawImage(m.el, cr.x, cr.y, cr.w, cr.h, 0, 0, view.width, view.height);
  };
  const zoom = h('input', { type: 'range', min: '1', max: '4', step: '0.01', value: '1', 'aria-label': t('themes.pic.zoom') });
  zoom.addEventListener('input', () => { c.zoom = Number(zoom.value); draw(); });
  let drag = null;
  view.addEventListener('pointerdown', (e) => { drag = { x: e.clientX, y: e.clientY, px: c.px, py: c.py }; view.setPointerCapture(e.pointerId); });
  view.addEventListener('pointermove', (e) => {
    if (!drag) return;
    const cr = cropRect(m, r, c), k = cr.w / view.getBoundingClientRect().width;
    const fx = m.w - cr.w, fy = m.h - cr.h;
    c.px = fx > 0 ? Math.min(1, Math.max(0, drag.px - (e.clientX - drag.x) * k / fx)) : 0.5;
    c.py = fy > 0 ? Math.min(1, Math.max(0, drag.py - (e.clientY - drag.y) * k / fy)) : 0.5;
    draw();
  });
  view.addEventListener('pointerup', () => { drag = null; });
  draw();
  const ok = await openSheet({ title: t('themes.pic.cut', { fmt: fmtLabel(fmt) }), text: t('themes.pic.cut.text'),
    body: h('div', { class: 'zt-cutbox' }, view, h('div', { class: 'rng zt-zoom' }, icon('search'), zoom)),
    actions: [{ label: t('themes.pic.cut.save'), cls: 'primary', value: true }, { label: t('common.cancel'), cls: 'outline', value: false }] });
  if (!ok) return undefined;
  const cr = cropRect(m, r, c);
  const o = FMT[fmt];
  const w = o.w ? Math.max(2, Math.round(Math.min(o.w, Math.max(cr.w, o.w * (fmt === '16x9' ? 1 : 0.5))))) : Math.round(cr.w);
  const hh = o.w ? Math.round(w * o.h / o.w) : Math.round(cr.h);
  const cv = h('canvas', { width: w, height: hh });
  const x = cv.getContext('2d');
  x.imageSmoothingQuality = 'high';
  x.drawImage(m.el, cr.x, cr.y, cr.w, cr.h, 0, 0, w, hh);
  return FMT[fmt].ext === 'jpg' ? blobOf(cv, 'image/jpeg', 0.92) : blobOf(cv, 'image/png');
}

// --- library actions ----------------------------------------------------------------------------------------------------

async function refresh() { await loadCovers(true); notify(); }

async function upload(id, fmt) {
  const input = h('input', { type: 'file', accept: '.png,.jpg,.jpeg,.webp,.gif,.mp4,.webm,.mov,image/*,video/*', class: 'sr' });
  input.addEventListener('change', async () => {
    const f = input.files[0];
    input.remove();
    if (!f) return;
    try {
      const blob = await cutter(f, fmt);
      if (!blob) return;
      const n = nextCoverN(files(), id, fmt);
      if (!n) { toast(t('themes.pic.full'), 'err'); return; }
      const name = `${id}_${fmt}_${n}.${FMT[fmt].ext}`;
      await sendFile('PUT', '/themes/covers/' + enc(name), new File([blob], name, { type: blob.type }), null, null);
      await loadCovers(true);
      editLayout((L) => chooseCover(L, files(), id, fmt, n));
      toast(t('upload.saved.toast', { name }), 'ok');
    } catch (e) { toastErr(e); }
  });
  document.body.append(input);
  input.click();
}

// An MP4 next to a still: the focused tile (1x1/2x3) or the background plays it (animated tiles, contract r2 D31).
async function addVideo(pic) {
  const input = h('input', { type: 'file', accept: '.mp4,video/mp4', class: 'sr' });
  input.addEventListener('change', async () => {
    const f = input.files[0];
    input.remove();
    if (!f) return;
    const name = pic.file.replace(/\.(png|jpe?g)$/, '.mp4');
    try {
      await sendFile('PUT', '/themes/covers/' + enc(name), f, { 'X-Replace': '1' }, null);
      toast(t('upload.saved.toast', { name }), 'ok');
      refresh();
    } catch (e) { toastErr(e); }
  });
  document.body.append(input);
  input.click();
}

async function remove(id, fmt, pic) {
  if (!(await confirmSheet({ title: t('themes.pic.delete', { file: pic.file }), text: t('themes.pic.delete.text'), ok: t('common.delete'), danger: true }))) return;
  try {
    if (pic.video) await del('/themes/covers/' + enc(pic.video)).catch(() => {});
    await del('/themes/covers/' + enc(pic.file));
    editLayout((L) => forgetCover(L, id, fmt, pic.n));
    await refresh();
  } catch (e) { toastErr(e); }
}

// A download by the console into the library (SteamGridDB or motionbgs), with progress; then that picture is used.
async function fetchInto(id, fmt, url, status) {
  let j;
  try { j = await post('/themes/covers/fetch', { url, title: id, fmt }); } catch (e) { return toastErr(e); }
  const bar = h('i'), label = h('span', { class: 'ell', text: t('themes.web.fetching', { file: j.file || '' }) });
  clear(status, h('div', { class: 'zt-upl' }, icon('download'), label, h('div', { class: 'prog ind' }, bar)));
  try {
    const end = await waitJob(j.job, (x) => {
      if (x.total) { bar.parentNode.classList.remove('ind'); bar.style.transform = `scaleX(${x.bytes / x.total})`; }
      label.textContent = t('themes.web.fetching', { file: x.file || j.file || '' }) + ' · ' + fmtBytes(x.bytes || 0);
    });
    clear(status);
    if (end.state !== 'done') return toast(end.error === 'convert_in_browser' ? t('themes.pic.convert') : t('themes.web.fetch_failed', { error: end.error || '?' }), 'err', 6000);
    await loadCovers(true);
    const m = /_(\d+)\.[a-z0-9]+$/.exec(end.file || j.file || '');
    if (m && !/\.mp4$/.test(end.file || j.file)) editLayout((L) => chooseCover(L, files(), id, fmt, Number(m[1])));
    else notify();
    toast(t('upload.saved.toast', { name: end.file || j.file }), 'ok');
  } catch (e) { clear(status); toastErr(e); }
}

// --- SteamGridDB and motionbgs -------------------------------------------------------------------------------------------

// Zhi's sgClean: a name SteamGridDB finds (no accents, no TM marks, no brackets, no "PS5 Edition").
export function sgClean(name) {
  let s = String(name || '');
  try { s = s.normalize('NFD').replace(/[̀-ͯ]/g, ''); } catch { /* old browser */ }
  return s.replace(/[®™©℠℗]/g, '').replace(/[‘’ʼ`]/g, "'").replace(/\([^)]*\)|\[[^\]]*\]/g, ' ')
    .replace(/\b(PS4|PS5)\s*(&|and|\/)\s*(PS4|PS5)\b/gi, ' ').replace(/\bPS[45]\b\s*(Edition)?/g, ' ')
    .replace(/[_|"]+/g, ' ').replace(/\s+/g, ' ').replace(/^[\s:-]+|[\s:-]+$/g, '').trim();
}

function sgBox(game, fmt, status) {
  const box = h('div', { class: 'zt-src' });
  const keyRow = row({ ic: 'lock', t: t('themes.web.sgdb.key'), s: ' ', end: icon('chev', 'i chev'), tap: async () => {
    const v = await promptSheet({ title: t('themes.web.sgdb.key'), text: t('themes.web.sgdb.key.text'), value: '', max: 32, placeholder: '0123abcd…',
      validate: (x) => (x && !/^[0-9a-fA-F]{32}$/.test(x.trim()) ? t('themes.web.sgdb.key.bad') : '') });
    if (v === undefined) return;
    try { const r = await put('/themes/web/key', { key: v.trim() }); paintKey(r.set); toast(r.set ? t('themes.web.sgdb.key.saved') : t('themes.web.sgdb.key.removed'), 'ok'); } catch (e) { toastErr(e); }
  } });
  const paintKey = (set) => { keyRow.querySelector('.s').textContent = set ? t('themes.web.sgdb.key.set') : t('themes.web.sgdb.key.unset'); };
  get('/themes/web/key').then((r) => paintKey(r.set), () => paintKey(false));
  const q = h('input', { class: 'field', type: 'search', placeholder: t('themes.web.sgdb.search'), 'aria-label': t('themes.web.sgdb.search'), autocomplete: 'off', spellcheck: 'false' });
  q.value = P.sg && P.sg.id === game.id ? P.sg.q : sgClean(game.name);
  const results = h('div');
  const animSw = h('label', { class: 'zt-inl' }, h('input', { type: 'checkbox', checked: P.anim || null, onchange: (e) => { P.anim = e.target.checked; if (P.sg && P.sg.game) grids(P.sg.game, 0); } }),
    h('span', { text: t('themes.pic.sgdb.anim') }));
  async function grids(g, page, grid) {
    P.sg = { id: game.id, q: q.value, game: g };
    if (!grid) {
      grid = h('div', { class: 'zt-web ' + (fmt === '16x9' ? '' : 'sq') });
      clear(results, h('div', { class: 'zt-wh' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: search }, icon('back'), t('themes.web.games')), h('span', { class: 'ell', text: g.name })), grid);
    }
    try {
      const r = await get(`/themes/web/sgdb/grids?id=${g.id}&fmt=${fmt}&page=${page}&anim=${P.anim ? 1 : 0}`);
      for (const it of r.data || []) {
        const use = async () => {
          if (!(await confirmSheet({ title: t('themes.pic.use'), text: `${g.name} · ${it.width}×${it.height}`, ok: t('themes.pic.download'),
            body: h('img', { class: 'zt-big', src: proxied(it.thumb), alt: '' }) }))) return;
          fetchInto(game.id, fmt, it.url, status);
        };
        grid.append(h('button', { class: 'zt-wi', type: 'button', onclick: use, title: `${it.width}×${it.height}` },
          h('img', { src: proxied(it.thumb), alt: '', loading: 'lazy' }), h('span', { class: 'tag mono', text: `${it.width}×${it.height}` + (it.animated ? ' · GIF' : '') })));
      }
      if (!grid.children.length) grid.append(h('p', { class: 'muted', text: t('themes.web.none') }));
      const shown = grid.querySelectorAll('.zt-wi').length;
      if ((r.total || 0) > shown) results.append(h('button', { class: 'btn outline', type: 'button', onclick: (e) => { e.target.remove(); grids(g, page + 1, grid); } }, t('themes.web.more')));
    } catch (e) { if (e.code === 'no_key') toast(t('themes.web.sgdb.key.needed'), 'err', 5200); else toastErr(e); }
  }
  async function search() {
    const text = q.value.trim();
    if (!text) return;
    clear(results, skeletonRows(2, false));
    try {
      const r = await get('/themes/web/sgdb/search?q=' + enc(text));
      clear(results, r.items.length ? h('div', { class: 'list' }, r.items.map((g) => row({ ic: 'pad', t: g.name,
        s: g.release_date ? String(new Date(g.release_date * 1000).getFullYear()) : '', end: icon('chev', 'i chev'), tap: () => grids(g, 0) })))
        : h('div', { class: 'list' }, empty('search', t('common.no_matches'), t('themes.web.none'))));
    } catch (e) { clear(results); if (e.code === 'no_key') toast(t('themes.web.sgdb.key.needed'), 'err', 5200); else toastErr(e); }
  }
  q.addEventListener('keydown', (e) => { if (e.key === 'Enter') search(); });
  if (P.sg && P.sg.id === game.id && P.sg.game) grids(P.sg.game, 0);
  return clear(box, h('div', { class: 'list' }, keyRow),
    h('div', { class: 'logbar' }, q, h('button', { class: 'btn primary', type: 'button', onclick: search }, icon('search'), t('themes.web.search'))),
    fmt !== 'logo' && fmt !== '16x9' ? animSw : null, results);
}

function mbgBox(game, status) {
  const results = h('div');
  const q = h('input', { class: 'field', type: 'search', placeholder: t('themes.web.mbg.search'), 'aria-label': t('themes.web.mbg.search'), autocomplete: 'off', spellcheck: 'false' });
  q.value = sgClean(game.name);
  const pick = async (it) => {
    const video = h('video', { class: 'zt-big', src: proxied(it.preview), poster: proxied(it.thumb), muted: true, loop: true, autoplay: true, playsInline: true });
    const ok = await confirmSheet({ title: it.title, text: t('themes.pic.mbg.text'), ok: t('themes.pic.download'), body: video });
    video.removeAttribute('src');
    if (ok) fetchInto(game.id, '16x9', it.download, status);
  };
  async function load(query, more) {
    if (!more) clear(results, skeletonRows(2, false));
    try {
      const r = await get('/themes/web/mbg/search' + query);
      let grid = results.querySelector('.zt-web');
      if (!more || !grid) { grid = h('div', { class: 'zt-web' }); clear(results, grid); }
      results.querySelectorAll('.zt-more').forEach((b) => b.remove());
      for (const it of r.items) grid.append(h('button', { class: 'zt-wi', type: 'button', onclick: () => pick(it), title: it.title },
        h('img', { src: proxied(it.thumb), alt: '', loading: 'lazy' }), h('span', { class: 'cap ell', text: it.title })));
      if (!grid.children.length) clear(results, h('div', { class: 'list' }, empty('search', t('common.no_matches'), t('themes.web.mbg.none'))));
      if (r.next) results.append(h('button', { class: 'btn outline zt-more', type: 'button', onclick: () => load('?p=' + enc(r.next), true) }, t('themes.web.more')));
    } catch (e) { if (!more) clear(results); toastErr(e); }
  }
  const search = () => { const text = q.value.trim(); if (text) load('?q=' + enc(text), false); };
  q.addEventListener('keydown', (e) => { if (e.key === 'Enter') search(); });
  return h('div', { class: 'zt-src' }, helpNote(t('themes.web.mbg.note')),
    h('div', { class: 'logbar' }, q, h('button', { class: 'btn primary', type: 'button', onclick: search }, icon('search'), t('themes.web.search'))), results);
}

// --- the page ----------------------------------------------------------------------------------------------------------

function thumb(src, label, cls) {
  const img = h('img', { src, alt: '', loading: 'lazy', draggable: false });
  img.addEventListener('error', () => img.replaceWith(h('span', { class: 'zt-noimg', text: label || '' })), { once: true });
  return h('span', { class: 'zt-pthumb ' + (cls || '') }, img);
}
const shapeCls = (fmt) => 'f' + fmt.replace('x', '-');

function detail(game, status) {
  const L = ed.layout.work, fs = files(), fmt = P.fmt;
  const formats = h('div', { class: 'zt-fmts' }, ORDER.map((f) => {
    const s = coverShown(L, fs, game.id, f), n = coverPics(fs, game.id, f).length;
    const src = s ? coverUrl(s.file, stamp(s.file)) : f === '1x1' ? appIconUrl(game.id) : f === '16x9' ? '/api/v1/apps/' + enc(game.id) + '/background' : '';
    return h('button', { class: 'zt-fmt', type: 'button', 'aria-pressed': String(f === fmt), onclick: () => { P.fmt = f; notify('select'); } },
      src ? thumb(src, '', shapeCls(f)) : h('span', { class: 'zt-pthumb ' + shapeCls(f) }, h('span', { class: 'zt-noimg', text: '—' })),
      h('span', { class: 'zt-fmtl' }, fmtLabel(f) + (n ? ' · ' + n : '')),
      FMT[f].role ? h('span', { class: 'badge solid sm', text: t('themes.pic.role.' + FMT[f].role) }) : h('span', { class: 'badge sm', text: t('themes.pic.later') }));
  }));
  const pics = coverPics(fs, game.id, fmt), shownNow = coverShown(L, fs, game.id, fmt);
  const own = h('button', { class: 'zt-pic ' + (shownNow ? '' : 'on'), type: 'button', onclick: () => editLayout((x) => { if (fmt === '16x9') x.backgrounds[game.id] = 0; else { x.covers[game.id] = { ...(x.covers[game.id] || {}), [fmt]: 0 }; } }) },
    fmt === '1x1' ? thumb(appIconUrl(game.id), '', shapeCls(fmt)) : fmt === '16x9' ? thumb('/api/v1/apps/' + enc(game.id) + '/background', '', shapeCls(fmt)) : h('span', { class: 'zt-pthumb ' + shapeCls(fmt) }),
    h('span', { class: 'zt-pl', text: fmt === '16x9' ? t('themes.pic.own_art') : fmt === 'logo' ? t('themes.pic.no_logo') : t('themes.pic.own_icon') }));
  const cards = pics.map((p) => h('div', { class: 'zt-pic' + (shownNow && shownNow.n === p.n ? ' on' : '') },
    h('button', { class: 'zt-pbtn', type: 'button', 'aria-label': t('themes.pic.use_n', { n: p.n }), onclick: () => editLayout((x) => chooseCover(x, fs, game.id, fmt, p.n)) },
      p.video ? h('span', { class: 'zt-pthumb ' + shapeCls(fmt) }, h('video', { src: coverUrl(p.video, stamp(p.video)), poster: coverUrl(p.file, stamp(p.file)), muted: true, loop: true, autoplay: true, playsInline: true }))
        : thumb(coverUrl(p.file, stamp(p.file)), '', shapeCls(fmt))),
    h('span', { class: 'zt-pl mono', text: '#' + p.n + (p.video ? ' · ' + t('themes.pic.animated') : '') }),
    h('span', { class: 'zt-pacts' },
      HOME_PLAYS_VIDEO && fmt !== 'logo' && fmt !== '92x43' ? h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('themes.pic.add_video'), title: t('themes.pic.add_video'), onclick: () => addVideo(p) }, icon('film')) : null,
      h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('common.delete'), title: t('common.delete'), onclick: () => remove(game.id, fmt, p) }, icon('trash')))));
  const roleNote = !FMT[fmt].role ? helpNote(t('themes.pic.later.text')) : fmt === '1x1' && !valueOf('customTilesOn') ? helpNote(t('themes.pic.tiles_off'))
    : fmt === '16x9' && !valueOf('customBgOn') ? helpNote(t('themes.pic.bg_off')) : null;
  return h('div', { class: 'zt-pdetail' },
    h('h2', { class: 'zt-gh' }, h('span', { text: game.name }), ' ', h('span', { class: 'muted mono zt-gid', text: game.id })),
    formats, roleNote,
    h('div', { class: 'zt-pics' }, own, cards,
      h('button', { class: 'zt-pic add', type: 'button', onclick: () => upload(game.id, fmt) }, h('span', { class: 'zt-pthumb ' + shapeCls(fmt) }, icon('upload')),
        h('span', { class: 'zt-pl', text: nextCoverN(fs, game.id, fmt) ? t('themes.pic.upload', { name: `${game.id}_${fmt}_${nextCoverN(fs, game.id, fmt)}` }) : t('themes.pic.full') }))),
    h('p', { class: 'hdr', text: 'SteamGridDB' }), sgBox(game, fmt, status),
    HOME_PLAYS_VIDEO && fmt === '16x9' ? [h('p', { class: 'hdr', text: 'motionbgs.com' }), mbgBox(game, status)] : null);
}

export function picturesPage() {
  const box = h('div', { class: 'zt-pictures' });
  const status = h('div', { class: 'zt-status' });
  const search = h('input', { class: 'field', type: 'search', placeholder: t('common.search_games'), 'aria-label': t('common.search_games'), autocomplete: 'off', spellcheck: 'false' });
  search.value = P.q;
  const list = h('div', { class: 'zt-pgames' });
  const right = h('div', { class: 'zt-pright' });
  const seg = segmented({ items: [{ id: 'game', label: t('themes.pv.games') }, { id: 'media', label: t('themes.pv.media') }], value: P.space, onChange: (id) => { P.space = id; paintList(); } });
  const paintList = () => {
    if (!ed.games || !ed.covers || !ed.layout) { clear(list, skeletonRows(4, false)); return; }
    const q = P.q.trim().toLowerCase(), fs = files();
    const games = ed.games.filter((g) => TITLE_RE.test(g.id) && (g.space || 'game') === P.space && (!q || (g.name + ' ' + g.id).toLowerCase().includes(q)));
    clear(list, games.length ? games.map((g) => {
      const s = coverShown(ed.layout.work, fs, g.id, '1x1');
      const count = ORDER.reduce((a, f) => a + coverPics(fs, g.id, f).length, 0);
      return h('button', { class: 'zt-pgame', type: 'button', 'aria-pressed': String(P.sel === g.id), title: g.name + ' (' + g.id + ')', onclick: () => { P.sel = g.id; notify('select'); } },
        thumb(s ? coverUrl(s.file, stamp(s.file)) : appIconUrl(g.id), g.id.slice(0, 4)), h('span', { class: 'ell zt-pgn', text: g.name || g.id }),
        count ? h('span', { class: 'zt-pcnt mono', text: String(count) }) : null);
    }) : h('p', { class: 'muted zt-empty', text: q ? t('common.no_matches') : t('themes.pic.no_games') }));
  };
  const switches = h('div');
  const paint = () => {
    clear(switches, fieldList(['customTilesOn', 'customBgOn', 'tileAnimOn']));
    paintList();
    const g = ed.games && ed.games.find((x) => x.id === P.sel);
    if (!g || !ed.layout || !ed.covers) { clear(right, h('div', { class: 'list' }, empty('image', t('themes.pic.pick'), t('themes.pic.pick.text')))); return; }
    clear(right, detail(g, status));
  };
  search.addEventListener('input', () => { P.q = search.value; paintList(); });
  watch(box, (kind) => { if (kind !== 'soft') { const y = window.scrollY; paint(); window.scrollTo(0, y); } });
  clear(box, h('h1', { class: 'zt-ph', text: t('themes.page.pictures') }), helpNote(t('themes.pic.help')),
    switches, status,
    h('div', { class: 'zt-pwrap' }, h('div', { class: 'zt-pleft' }, seg, search, list), right));
  paint();
  Promise.all([loadGames(), loadCovers(), loadLayout()]).then(() => { if (box.isConnected) paint(); }, (e) => toastErr(e));
  return box;
}
