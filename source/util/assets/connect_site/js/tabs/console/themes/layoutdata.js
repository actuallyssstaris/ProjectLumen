/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// The personal Home layout (/themes/layout, themes contract r2 3.2) as the editor changes it: folders (Zhi's foldMove,
// foldMerge, foldHash, foldMosaicName on our JSON instead of his field text), the merge after a 412 (the console changed the
// file meanwhile), and the cover library rules (Zhi's kPics/kNext/kShown/kChoose on layout.covers/backgrounds).
// Pure (no DOM): the Node tests load this file as it is.

export const TITLE_RE = /^[A-Z]{4}[0-9]{5}$/;
export const COVER_RE = /^([A-Z]{4}[0-9]{5})_(1x1|2x3|92x43|16x9|logo)_([1-9][0-9]{0,2})\.(png|jpg|jpeg|mp4)$/;
export const FOLDER_ICON_RE = /^[A-Za-z0-9_-][A-Za-z0-9._-]{0,79}\.png$/;
export const FORMATS = ['1x1', '2x3', '92x43', '16x9', 'logo'];
export const MAX_FOLDERS = 64;

export function emptyLayout() {
  return { format: 1, folders: [], default_icon: '', order: { game: [], media: [] }, covers: {}, backgrounds: {} };
}
// A copy with every part present (an old or partial reply still works).
export function normLayout(l) {
  const e = emptyLayout(), x = l || {};
  return {
    format: 1,
    folders: (x.folders || []).map((f) => ({ name: String(f.name || ''), space: f.space === 'media' ? 'media' : 'game', pos: Number.isInteger(f.pos) && f.pos >= 0 ? f.pos : null,
      icon: f.icon || '', color: f.color || '', alpha: f.alpha == null || f.alpha < 0 ? null : Number(f.alpha), titles: [...(f.titles || [])] })),
    default_icon: x.default_icon || '',
    order: { game: [...((x.order && x.order.game) || e.order.game)], media: [...((x.order && x.order.media) || e.order.media)] },
    covers: JSON.parse(JSON.stringify(x.covers || {})),
    backgrounds: { ...(x.backgrounds || {}) },
  };
}
// What PUT /themes/layout takes: pos/alpha left out when they follow the theme.
export function layoutBody(l) {
  const n = normLayout(l);
  return { ...n, folders: n.folders.map((f) => {
    const o = { name: f.name, space: f.space, icon: f.icon, color: f.color, alpha: f.alpha, titles: f.titles };
    if (f.pos != null) o.pos = f.pos;
    return o;
  }) };
}
export const sameLayout = (a, b) => JSON.stringify(layoutBody(a)) === JSON.stringify(layoutBody(b));

// Folder names round-trip to Zhi's field text: 1..40 UTF-8 bytes, no control characters, none of ; : | , ' " \.
export function folderNameError(name, folders, self) {
  const n = String(name || '').trim();
  if (!n) return 'empty';
  if (new TextEncoder().encode(n).length > 40) return 'long';
  if (/[\u0000-\u001f\u007f;:|,'"\\]/.test(n)) return 'chars';
  if ((folders || []).some((f) => f !== self && f.name === n)) return 'taken';
  return '';
}
export function newFolderName(folders, base = 'Folder') {
  let n = folders.length + 1;
  while (folders.some((f) => f.name === base + ' ' + n)) n++;
  return base + ' ' + n;
}

// Zhi's foldMove: title out of every folder, then into folder `to` (index; -1 = back to the row), before `before` when given.
export function moveTitle(layout, id, to, before) {
  for (const f of layout.folders) f.titles = f.titles.filter((x) => x !== id);
  const f = layout.folders[to];
  if (f) {
    const at = before ? f.titles.indexOf(before) : -1;
    if (at < 0) f.titles.push(id); else f.titles.splice(at, 0, id);
  }
  return layout;
}
// Move an item of a list to index `to` (drag reorder).
export function moveItem(list, from, to) {
  if (from < 0 || from >= list.length) return list;
  const [x] = list.splice(from, 1);
  list.splice(Math.max(0, Math.min(list.length, to)), 0, x);
  return list;
}

// Zhi's foldMerge on folder objects: the page's changes (was -> mine) put onto the console's folders (now). Per folder (same
// name, else same first game, else same place): name, icon, place, space, colour, opacity, games added and removed; folders
// made or deleted on the page too. Empty folders are kept only when made on the page.
export function mergeFolders(was, now, mine) {
  const used = [];
  const res = now.map((f) => ({ ...f, titles: [...f.titles] }));
  const same = (a, b) => a.name === b.name || (a.titles[0] && a.titles[0] === b.titles[0]);
  was.forEach((wf, i) => {
    const mf = mine.find((m) => !used.includes(m) && same(m, wf)) ||
      (mine[i] && !used.includes(mine[i]) && !was.some((o) => o !== wf && same(mine[i], o)) ? mine[i] : null);
    const target = res.find((r) => same(r, wf));
    if (!mf) { if (target) res.splice(res.indexOf(target), 1); return; }
    used.push(mf);
    if (!target) return;
    for (const k of ['name', 'icon', 'pos', 'space', 'color', 'alpha']) if (mf[k] !== wf[k]) target[k] = mf[k];
    const added = mf.titles.filter((id) => !wf.titles.includes(id));
    const removed = wf.titles.filter((id) => !mf.titles.includes(id));
    target.titles = target.titles.filter((id) => !removed.includes(id));
    for (const id of added) {
      for (const r of res) if (r !== target) r.titles = r.titles.filter((x) => x !== id);
      if (!target.titles.includes(id)) target.titles.push(id);
    }
    if (mf.titles.join() !== wf.titles.join() && !added.length && !removed.length) { // only the order changed on the page
      const rest = target.titles.filter((id) => !mf.titles.includes(id));
      target.titles = mf.titles.filter((id) => target.titles.includes(id)).concat(rest);
    }
  });
  for (const m of mine) if (!used.includes(m)) {
    const copy = { ...m, titles: [...m.titles] };
    for (const r of res) r.titles = r.titles.filter((x) => !copy.titles.includes(x));
    res.push(copy);
  }
  const made = new Set(mine.filter((m) => !was.some((w) => same(m, w))).map((m) => m.name));
  return res.filter((r) => r.titles.length || made.has(r.name));
}

const changed = (a, b) => JSON.stringify(a) !== JSON.stringify(b);
// The three-way merge after 412 (themes contract r2 7.4): folders by mergeFolders, the rest "mine wins per key".
export function mergeLayout(base, theirs, mine) {
  const b = normLayout(base), t = normLayout(theirs), m = normLayout(mine);
  const out = normLayout(t);
  out.folders = mergeFolders(b.folders, t.folders, m.folders);
  if (m.default_icon !== b.default_icon) out.default_icon = m.default_icon;
  for (const s of ['game', 'media']) if (changed(m.order[s], b.order[s])) out.order[s] = m.order[s];
  for (const part of ['covers', 'backgrounds']) {
    const keys = new Set([...Object.keys(b[part]), ...Object.keys(m[part])]);
    for (const k of keys) {
      if (!changed(m[part][k], b[part][k])) continue;
      if (m[part][k] === undefined) delete out[part][k]; else out[part][k] = m[part][k];
    }
  }
  return out;
}

// Zhi's foldHash (djb2-xor), as 8 hex digits for our mosaic names.
export function foldHash(t) {
  let h = 5381;
  for (let i = 0; i < t.length; i++) h = ((h * 33) ^ t.charCodeAt(i)) >>> 0;
  return h.toString(16).padStart(8, '0');
}
// The theme's opacity/colour of a folder.
export const folderAlpha = (f, def) => (f.alpha != null ? f.alpha : def == null || def === '' ? 1 : Math.max(0, Math.min(1, Number(def))));
export const folderColour = (f, def) => f.color || (/^#[0-9a-f]{6}/i.test(def || '') ? def.slice(0, 7) : '#24345a');
// Zhi's foldMosaicName: the same first three games, colour, opacity and "+N" give the same picture.
export function mosaicName(f, colourDef, alphaDef) {
  const more = f.titles.length > 3 ? '+' + (f.titles.length - 3) : '';
  return 'mosaic_' + foldHash(f.titles.slice(0, 3).join(',') + folderColour(f, colourDef) + folderAlpha(f, alphaDef) + (more ? more + 'b' : '')) + '.png';
}
export const isMosaic = (icon) => /^mosaic_[0-9a-f]{8}\.png$/.test(icon || '');

// ---- covers library (D24) ---------------------------------------------------------------------------------------------

// Pictures of a title in a format: [{n, file, video}] sorted by n; video = the .mp4 with the same stem, when there.
export function coverPics(files, id, fmt) {
  const names = new Set(files);
  const out = [];
  for (const f of files) {
    const m = COVER_RE.exec(f);
    if (!m || m[1] !== id || m[2] !== fmt || m[4] === 'mp4') continue;
    const stem = f.replace(/\.(png|jpe?g)$/, '');
    out.push({ n: Number(m[3]), file: f, video: names.has(stem + '.mp4') ? stem + '.mp4' : '' });
  }
  return out.sort((a, b) => a.n - b.n);
}
// The next free number for a title/format (Zhi: the highest + 1); 0 when 999 is in use.
export function nextCoverN(files, id, fmt) {
  let max = 0;
  for (const f of files) { const m = COVER_RE.exec(f); if (m && m[1] === id && m[2] === fmt) max = Math.max(max, Number(m[3])); }
  return max >= 999 ? 0 : max + 1;
}
// The chosen number: layout.backgrounds for 16x9, layout.covers[id][fmt] for the others; undefined = not chosen.
export function coverChoice(layout, id, fmt) {
  if (fmt === '16x9') return layout.backgrounds[id];
  return layout.covers[id] ? layout.covers[id][fmt] : undefined;
}
// Zhi's kShown: the picture used now ({n, file, video}) or null (the game's own icon/art). Not chosen = the first picture.
export function coverShown(layout, files, id, fmt) {
  const pics = coverPics(files, id, fmt), n = coverChoice(layout, id, fmt);
  if (!pics.length || n === 0) return null;
  return pics.find((p) => p.n === n) || pics[0];
}
// Zhi's kChoose: the first picture is the default and is not written; 0 = own icon/art.
export function chooseCover(layout, files, id, fmt, n) {
  const pics = coverPics(files, id, fmt);
  const dflt = pics.length && n === pics[0].n;
  if (fmt === '16x9') {
    if (dflt) delete layout.backgrounds[id]; else layout.backgrounds[id] = n;
  } else {
    const c = { ...(layout.covers[id] || {}) };
    if (dflt) delete c[fmt]; else c[fmt] = n;
    if (Object.keys(c).length) layout.covers[id] = c; else delete layout.covers[id];
  }
  return layout;
}
// After a picture is deleted: a choice that named it goes back to the first picture.
export function forgetCover(layout, id, fmt, n) {
  if (coverChoice(layout, id, fmt) !== n) return layout;
  if (fmt === '16x9') delete layout.backgrounds[id];
  else { delete layout.covers[id][fmt]; if (!Object.keys(layout.covers[id]).length) delete layout.covers[id]; }
  return layout;
}
