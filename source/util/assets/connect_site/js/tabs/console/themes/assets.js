/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// A theme's files (#/console/themes/assets/<name>): wallpapers (.mp4 / .png / .jpg), icons (.png) and fonts (.ttf / .otf) in
// the theme's own folders, uploaded with progress, previewed and deleted. Wallpapers also come from SteamGridDB heroes (the
// user's own API key, kept on the console) and motionbgs.com live wallpapers, as in Zhi's editor: searched through the
// console, shown through its picture proxy, downloaded by the console straight into the theme (a fetch job).
import { h, icon, clear, empty, errorState, skeletonRows, row } from '../../../ui/dom.js';
import { pageHead, segmented, helpNote, sectionLabel } from '../../../ui/kit.js';
import { get, put, post, del, enc } from '../../../api.js';
import { toast, toastErr } from '../../../ui/toast.js';
import { openSheet, confirmSheet, promptSheet } from '../../../ui/sheet.js';
import { t, fmtBytes, fmtPct } from '../../../i18n.js';
import { go } from '../../../router.js';
import { creditBar, crumb, toList, assetUrl, proxied, isVideo, isPicture, sendFile, waitJob, safeName } from './common.js';
import { themeChanged } from './editor.js';

const KINDS = [{ id: 'wallpapers', icon: 'image', accept: '.mp4,.png,.jpg,.jpeg', exts: /\.(mp4|png|jpe?g)$/i },
  { id: 'icons', icon: 'grid', accept: '.png', exts: /\.png$/i }, { id: 'fonts', icon: 'file', accept: '.ttf,.otf', exts: /\.(ttf|otf)$/i }];
let kind = 'wallpapers';

export { safeName }; // moved to common.js (the icon window and the pictures page use it too)

async function useAsWallpaper(name, file) {
  if (!(await confirmSheet({ title: t('themes.assets.use.title'), text: t('themes.assets.use.text', { file, name }), ok: t('themes.assets.use.ok') }))) return;
  try {
    await put('/themes/' + enc(name), { values: { wallpaper: file, wallpaperOn: true } });
    themeChanged(name);
    toast(t('themes.assets.use.done'), 'ok');
  } catch (e) { toastErr(e); }
}

function tile(name, k, x, reload) {
  const src = assetUrl(name, k, x.name, x.modified);
  const media = k === 'fonts' ? h('span', { class: 'zt-font', text: 'Aa' })
    : isVideo(x.name) ? h('video', { src: src + '#t=0.5', muted: true, playsInline: true, preload: 'metadata' })
      : h('img', { src, alt: '', loading: 'lazy', decoding: 'async' });
  if (k === 'fonts') {
    const face = 'zt-' + x.name.replace(/[^A-Za-z0-9]/g, '');
    try { const f = new FontFace(face, `url(${src})`); f.load().then(() => { document.fonts.add(f); media.style.fontFamily = `"${face}"`; }, () => {}); } catch { /* no FontFace: plain text */ }
  }
  const remove = async (e) => {
    e.stopPropagation();
    if (!(await confirmSheet({ title: t('themes.assets.delete.title', { file: x.name }), text: t('themes.assets.delete.text'), ok: t('common.delete'), danger: true }))) return;
    try { await del(`/themes/${enc(name)}/assets/${k}/${enc(x.name)}`); themeChanged(name); toast(t('themes.assets.deleted', { file: x.name }), 'ok'); reload(); } catch (err) { toastErr(err); }
  };
  const open = () => {
    const big = isVideo(x.name) ? h('video', { class: 'zt-big', src, controls: true, muted: true, playsInline: true, autoplay: true, loop: true })
      : k === 'fonts' ? h('p', { class: 'zt-big zt-font', style: media.style.cssText, text: 'AaBbCc 0123 ★' }) : h('img', { class: 'zt-big', src, alt: '' });
    openSheet({ title: x.name, text: fmtBytes(x.bytes), body: big, actions: [
      k === 'wallpapers' ? { label: t('themes.assets.use.ok'), cls: 'primary', onclick: (close) => { close(); useAsWallpaper(name, x.name); } } : null,
      { label: t('common.download'), cls: 'outline', onclick: (close) => { close(); const a = h('a', { href: src, download: x.name }); document.body.append(a); a.click(); a.remove(); } },
      { label: t('common.close'), cls: 'ghost', value: undefined }].filter(Boolean) });
  };
  return h('div', { class: 'zt-asset', role: 'button', tabindex: '0', onclick: open, onkeydown: (e) => { if (e.key === 'Enter') open(); } },
    h('div', { class: 'zt-am' }, media),
    h('div', { class: 'zt-an' }, h('span', { class: 'ell', text: x.name }), h('span', { class: 'muted mono', text: fmtBytes(x.bytes) })),
    h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('common.delete'), title: t('common.delete'), onclick: remove }, icon('trash')));
}

function uploader(name, k, reload) {
  const spec = KINDS.find((x) => x.id === k);
  const input = h('input', { id: 'zt-up-' + k, type: 'file', accept: spec.accept, class: 'sr', onchange: () => { const f = input.files[0]; input.value = ''; if (f) start(f); } });
  const card = h('div', { class: 'upcard' });
  const idle = () => {
    const drop = h('label', { class: 'drop', for: input.id }, h('span', { class: 'ic' }, icon('upload')),
      h('span', { class: 'tx' }, h('span', { class: 't', text: t('themes.assets.upload.' + k) }), h('p', { text: t('themes.assets.upload.tip.' + k) })),
      h('span', { class: 'btn primary' }, icon('file'), t('common.choose_file')));
    for (const ev of ['dragenter', 'dragover']) drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.add('over'); });
    for (const ev of ['dragleave', 'drop']) drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.remove('over'); });
    drop.addEventListener('drop', (e) => { const f = e.dataTransfer.files[0]; if (f) start(f); });
    clear(card, drop, input);
  };
  async function start(file, replace) {
    if (!spec.exts.test(file.name)) return toast(t('upload.choose_type', { types: spec.accept.replaceAll(',', ', ') }), 'err');
    const target = safeName(file.name);
    if (!target) return toast(t('upload.err.invalid_name'), 'err');
    const bar = h('i'), pct = h('span', { class: 'mono', text: fmtPct(0) });
    const job = sendFile('PUT', `/themes/${enc(name)}/assets/${k}/${enc(target)}`, file, replace ? { 'X-Replace': '1' } : null,
      (f) => { bar.style.transform = `scaleX(${f})`; pct.textContent = fmtPct(Math.floor(f * 100) / 100); });
    clear(card, h('div', { class: 'up' },
      h('div', { class: 'top' }, h('span', { class: 'ic' }, icon('upload')), h('div', { class: 'tx' }, h('p', { class: 't ell', text: target }),
        h('p', { class: 'muted mono', style: { fontSize: '.8125rem' }, text: fmtBytes(file.size) })), pct),
      h('div', { class: 'prog' }, bar),
      h('div', { class: 'acts' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: () => job.abort() }, icon('x'), t('common.cancel')))), input);
    try {
      await job;
      idle();
      themeChanged(name);
      toast(t('upload.saved.toast', { name: target }), 'ok');
      reload();
      if (k === 'wallpapers') useAsWallpaper(name, target);
    } catch (e) {
      idle();
      if (e.code === 'aborted') return;
      if (e.code === 'exists' && !replace) {
        if (await confirmSheet({ title: t('upload.replace.title'), text: t('upload.replace.text', { name: target }), ok: t('common.replace'), danger: true })) start(file, true);
        return;
      }
      toastErr(e);
    }
  }
  idle();
  return card;
}

// --- web: SteamGridDB and motionbgs ------------------------------------------------------------------------------

// The download runs on the console; a row shows its progress until it ends.
async function fetchInto(name, url, file, status, reload) {
  let j;
  try { j = await post(`/themes/${enc(name)}/assets/wallpapers/fetch`, { url, file }); } catch (e) {
    if (e.code === 'exists' && (await confirmSheet({ title: t('upload.replace.title'), text: t('upload.replace.text', { name: file }), ok: t('common.replace'), danger: true }))) {
      try { j = await post(`/themes/${enc(name)}/assets/wallpapers/fetch`, { url, file, replace: true }); } catch (e2) { return toastErr(e2); }
    } else return toastErr(e);
  }
  const bar = h('i'), label = h('span', { class: 'ell', text: t('themes.web.fetching', { file }) });
  clear(status, h('div', { class: 'zt-upl' }, icon('download'), label, h('div', { class: 'prog' + (j.total ? '' : ' ind') }, bar)));
  try {
    const end = await waitJob(j.job, (x) => {
      if (x.total) { bar.parentNode.classList.remove('ind'); bar.style.transform = `scaleX(${x.bytes / x.total})`; }
      label.textContent = t('themes.web.fetching', { file }) + ' · ' + fmtBytes(x.bytes || 0);
    });
    clear(status);
    if (end.state !== 'done') return toast(t('themes.web.fetch_failed', { error: end.error || '?' }), 'err', 5200);
    toast(t('upload.saved.toast', { name: file }), 'ok');
    themeChanged(name);
    reload();
    useAsWallpaper(name, file);
  } catch (e) { clear(status); toastErr(e); }
}

function sgdbBox(name, status, reload) {
  const keyRow = row({ ic: 'lock', t: t('themes.web.sgdb.key'), s: ' ', end: icon('chev', 'i chev'), tap: async () => {
    const v = await promptSheet({ title: t('themes.web.sgdb.key'), text: t('themes.web.sgdb.key.text'), value: '', max: 32, placeholder: '0123abcd…',
      validate: (x) => (x && !/^[0-9a-fA-F]{32}$/.test(x.trim()) ? t('themes.web.sgdb.key.bad') : '') });
    if (v === undefined) return;
    try { const r = await put('/themes/web/key', { key: v.trim() }); paintKey(r.set); toast(r.set ? t('themes.web.sgdb.key.saved') : t('themes.web.sgdb.key.removed'), 'ok'); } catch (e) { toastErr(e); }
  } });
  const paintKey = (set) => { keyRow.querySelector('.s').textContent = set ? t('themes.web.sgdb.key.set') : t('themes.web.sgdb.key.unset'); };
  get('/themes/web/key').then((r) => paintKey(r.set), () => paintKey(false));
  const results = h('div');
  const q = h('input', { class: 'field', type: 'search', placeholder: t('themes.web.sgdb.search'), 'aria-label': t('themes.web.sgdb.search'), autocomplete: 'off', spellcheck: 'false' });
  const heroes = async (game, page = 0, grid = null) => {
    if (!grid) {
      grid = h('div', { class: 'zt-web' });
      clear(results, h('div', { class: 'zt-wh' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: search }, icon('back'), t('themes.web.games')),
        h('span', { class: 'ell', text: game.name })), grid);
    }
    grid.append(...skeletonRows(1, false).children);
    try {
      const r = await get(`/themes/web/sgdb/heroes?id=${game.id}&page=${page}`);
      grid.querySelectorAll('.row').forEach((x) => x.remove());
      for (const it of r.items) {
        const ext = /\.png$/i.test(it.url) ? '.png' : '.jpg';
        const pick = async () => {
          if (!(await confirmSheet({ title: t('themes.web.add'), text: `${game.name} · ${it.width}×${it.height}`, ok: t('themes.web.add'),
            body: h('img', { class: 'zt-big', src: proxied(it.thumb), alt: '' }) }))) return;
          fetchInto(name, it.url, safeName(`sgdb-${game.id}-${it.id}${ext}`), status, reload);
        };
        grid.append(h('button', { class: 'zt-wi', type: 'button', onclick: pick, title: `${it.width}×${it.height}` },
          h('img', { src: proxied(it.thumb), alt: '', loading: 'lazy' }), h('span', { class: 'tag mono', text: `${it.width}×${it.height}` })));
      }
      if (!grid.children.length) grid.append(h('p', { class: 'muted', text: t('themes.web.none') }));
      const total = r.total || 0, shown = (page + 1) * (r.limit || 50);
      if (total > shown) results.append(h('button', { class: 'btn outline', type: 'button', onclick: (e) => { e.target.remove(); heroes(game, page + 1, grid); } }, t('themes.web.more')));
    } catch (e) { grid.querySelectorAll('.row').forEach((x) => x.remove()); toastErr(e); }
  };
  async function search() {
    const text = q.value.trim();
    if (!text) return;
    clear(results, skeletonRows(3, false));
    try {
      const r = await get('/themes/web/sgdb/search?q=' + enc(text));
      clear(results, r.items.length ? h('div', { class: 'list' }, r.items.map((g) => row({ ic: 'pad', t: g.name,
        s: g.release_date ? String(new Date(g.release_date * 1000).getFullYear()) : '', end: icon('chev', 'i chev'), tap: () => heroes(g) })))
        : h('div', { class: 'list' }, empty('search', t('common.no_matches'), t('themes.web.none'))));
    } catch (e) {
      clear(results);
      if (e.code === 'no_key') toast(t('themes.web.sgdb.key.needed'), 'err', 5200); else toastErr(e);
    }
  }
  q.addEventListener('keydown', (e) => { if (e.key === 'Enter') search(); });
  return h('div', { class: 'zt-src' }, h('div', { class: 'list' }, keyRow),
    h('div', { class: 'logbar' }, q, h('button', { class: 'btn primary', type: 'button', onclick: search }, icon('search'), t('themes.web.search'))), results);
}

function mbgBox(name, status, reload) {
  const results = h('div');
  const q = h('input', { class: 'field', type: 'search', placeholder: t('themes.web.mbg.search'), 'aria-label': t('themes.web.mbg.search'), autocomplete: 'off', spellcheck: 'false' });
  const pick = async (it) => {
    const video = h('video', { class: 'zt-big', src: proxied(it.preview), poster: proxied(it.thumb), muted: true, loop: true, autoplay: true, playsInline: true });
    const ok = await confirmSheet({ title: it.title, text: [it.quality, t('themes.web.mbg.hd')].filter(Boolean).join(' · '), ok: t('themes.web.add'),
      body: h('div', null, video, h('a', { class: 'zt-src-link', href: it.page, target: '_blank', rel: 'noopener noreferrer', text: t('themes.web.mbg.open') })) });
    video.removeAttribute('src');
    if (ok) fetchInto(name, it.download, safeName(`mbg-${it.id}-${it.title}`.slice(0, 60)) + '.mp4', status, reload);
  };
  const paint = (r, more) => {
    let grid = results.querySelector('.zt-web');
    if (!more || !grid) { grid = h('div', { class: 'zt-web' }); clear(results, grid); }
    results.querySelectorAll('.zt-more').forEach((b) => b.remove());
    for (const it of r.items)
      grid.append(h('button', { class: 'zt-wi', type: 'button', onclick: () => pick(it), title: it.title },
        h('img', { src: proxied(it.thumb), alt: '', loading: 'lazy' }), h('span', { class: 'cap ell', text: it.title }), it.quality ? h('span', { class: 'tag mono', text: it.quality }) : null));
    if (!grid.children.length) clear(results, h('div', { class: 'list' }, empty('search', t('common.no_matches'), t('themes.web.mbg.none'))));
    if (r.next) results.append(h('button', { class: 'btn outline zt-more', type: 'button', onclick: () => load('?p=' + enc(r.next), true) }, t('themes.web.more')));
  };
  async function load(query, more) {
    if (!more) clear(results, skeletonRows(3, false));
    try { paint(await get('/themes/web/mbg/search' + query), more); } catch (e) { if (!more) clear(results); toastErr(e); }
  }
  const search = () => { const text = q.value.trim(); if (text) load('?q=' + enc(text), false); };
  q.addEventListener('keydown', (e) => { if (e.key === 'Enter') search(); });
  return h('div', { class: 'zt-src' }, helpNote(t('themes.web.mbg.note')),
    h('div', { class: 'logbar' }, q, h('button', { class: 'btn primary', type: 'button', onclick: search }, icon('search'), t('themes.web.search'))), results);
}

// --- page ----------------------------------------------------------------------------------------------------------

export function assetsView(name) {
  const grid = h('div', null, skeletonRows(3, false));
  const up = h('div');
  const web = h('div', { class: 'zt-webs' });
  const status = h('div', { class: 'zt-status' });
  const reload = async () => {
    try {
      const a = await get('/themes/' + enc(name) + '/assets');
      const items = a[kind] || [];
      clear(grid, items.length ? h('div', { class: 'zt-assets' }, items.map((x) => tile(name, kind, x, reload)))
        : h('div', { class: 'list' }, empty(KINDS.find((x) => x.id === kind).icon, t('themes.assets.empty'), t('themes.assets.empty.' + kind))));
    } catch (e) { clear(grid, h('div', { class: 'list' }, errorState(e, reload))); }
  };
  const paintKind = () => {
    clear(up, uploader(name, kind, reload));
    clear(web, kind !== 'wallpapers' ? null : [
      h('div', { class: 'section' }, sectionLabel('SteamGridDB'), sgdbBox(name, status, reload)),
      h('div', { class: 'section' }, sectionLabel('motionbgs.com'), mbgBox(name, status, reload))]);
    reload();
  };
  const seg = segmented({ items: KINDS.map((k) => ({ id: k.id, label: t('themes.kind.' + k.id), icon: k.icon })), value: kind, label: t('themes.assets.title'),
    onChange: (id) => { kind = id; paintKind(); } });
  paintKind();
  return h('div', null, crumb(t('themes.title'), toList), creditBar(),
    pageHead({ title: t('themes.assets.title'), sub: name, acts: h('button', { class: 'btn outline icon', type: 'button', 'aria-label': t('themes.act.edit'), title: t('themes.act.edit'),
      onclick: () => go('console', 'themes', 'edit', name) }, icon('brush')) }),
    seg, up, status, grid, web);
}
