// Destination folder sheet for Copy / Move: drives on top, the folder's path, its subfolders; "Copy here" / "Move here"
// only where writing is allowed (and, for a move, not where the items already are or inside themselves).
import { h, icon, clear, skeletonRows, errorState, empty } from '../../ui/dom.js';
import { t } from '../../i18n.js';
import { get, enc } from '../../api.js';
import { openSheet } from '../../ui/sheet.js';
import { fi } from './kinds.js';
import { base, parent } from './ops.js';

export function pickFolder({ op, paths, roots, start }) {
  const n = paths.length;
  let cur = start, data = null, seq = 0;
  const chips = h('div', { class: 'chips fm-pchips', role: 'tablist' });
  const crumb = h('div', { class: 'fm-pcrumb' });
  const list = h('div', { class: 'fm-plist' });
  const save = op === 'zip' || op === 'unzip'; // where a new zip / unpacked folder goes
  const ok = h('button', { class: 'btn primary', type: 'button' }, fi(op === 'move' ? 'movefolder' : save ? 'archive' : 'copy'), op === 'move' ? t('files.pick.move_here') : save ? t('files.pick.save_here') : t('files.pick.copy_here'));
  const why = h('p', { class: 'hint fm-pwhy' });
  const bad = (dir) => (!data || !data.writable ? t('files.pick.read_only')
    : paths.some((p) => dir === p || dir.startsWith(p + '/')) ? t('files.pick.inside')
      : op === 'move' && paths.every((p) => parent(p) === dir) ? t('files.pick.same') : '');

  async function open(dir) {
    const mine = ++seq;
    cur = dir;
    paintTop();
    clear(list, skeletonRows(4, false));
    ok.disabled = true;
    try {
      data = await get('/files/list?path=' + enc(dir));
      if (mine !== seq) return;
    } catch (e) { if (mine === seq) clear(list, errorState(e, () => open(dir))); return; }
    const dirs = data.entries.filter((e) => e.type === 'dir');
    clear(list, dirs.length ? h('div', { class: 'list' }, dirs.map((e) => {
      const p = (dir === '/' ? '' : dir) + '/' + e.name;
      const off = paths.includes(p);
      return h('button', { class: 'row tap' + (off ? ' dis' : ''), type: 'button', disabled: off || null, onclick: () => open(p) },
        h('span', { class: 'ic' }, fi('folder')), h('span', { class: 'tx' }, h('span', { class: 't', text: e.name })), icon('chev', 'i chev'));
    })) : h('div', { class: 'list' }, empty('folder', t('files.pick.no_folders'))));
    const why1 = bad(dir);
    ok.disabled = !!why1;
    why.textContent = why1;
  }

  function paintTop() {
    const root = rootOf(roots, cur);
    clear(chips, roots.map((r) => h('button', { class: 'chip', type: 'button', role: 'tab', 'aria-selected': String(r === root), onclick: () => open(r.path) },
      r.writable ? null : icon('lock'), r.label)));
    const segs = [];
    let p = root ? root.path : '/';
    segs.push([root ? root.label : '/', p]);
    for (const part of cur.slice(p.length).split('/').filter(Boolean)) { p = (p === '/' ? '' : p) + '/' + part; segs.push([part, p]); }
    clear(crumb, cur !== (root && root.path) ? h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('files.up'), onclick: () => open(parent(cur)) }, icon('back')) : null,
      h('span', { class: 'path' }, segs.map(([label, path], i) => [i ? icon('chev', 'i sep') : null,
        h('button', { type: 'button', class: i === segs.length - 1 ? 'on' : '', onclick: () => open(path) }, label)])));
    requestAnimationFrame(() => { const s = crumb.querySelector('.path'); if (s) s.scrollLeft = s.scrollWidth * (document.dir === 'rtl' ? -1 : 1); });
  }

  return openSheet({
    title: op === 'move' ? t('files.pick.move_title', { n }) : save ? t('files.pick.save_title') : t('files.pick.copy_title', { n }),
    text: n === 1 ? base(paths[0]) : t('files.n_items', { n }),
    body: h('div', { class: 'fm-pick' }, chips, crumb, list),
    actions: [{ label: t('common.cancel'), cls: 'outline', value: null }],
    onOpen: (close, sheet) => {
      sheet.classList.add('fm-psheet');
      ok.onclick = () => close(cur);
      sheet.querySelector('.sf').prepend(ok);
      sheet.querySelector('.sf').append(why); // beside the buttons: the reason "Move here" is off stays on screen
      open(start);
    },
  });
}

export const rootOf = (roots, p) => roots.filter((r) => p === r.path || p.startsWith(r.path === '/' ? '/' : r.path + '/'))
  .sort((a, b) => b.path.length - a.path.length)[0] || null;
