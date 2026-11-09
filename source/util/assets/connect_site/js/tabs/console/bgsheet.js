// The hero's pencil: Home's background (video, picture or none) and its particles, picked from the Shell Menu's own rows
// (home_bg_video, home_bg_image, home_particles: first toggle = on, first choice = the file or style, the folder row = upload)
// and applied through those rows, so the TV changes with it; the hero follows through SSE `look`.
import { h, icon, clear } from '../../ui/dom.js';
import { openSheet } from '../../ui/sheet.js';
import { toastErr } from '../../ui/toast.js';
import { getPage, cachedPage, apply, uploadBlock } from '../shellmenu.js';
import { t } from '../../i18n.js';

const PAGES = { video: 'home_bg_video', picture: 'home_bg_image', particles: 'home_particles' };
const ICONS = { video: 'film', picture: 'image', particles: 'sparkles', none: 'xcircle' };

function parts(kind) {
  const d = cachedPage(PAGES[kind]) || { rows: [] };
  const rows = d.rows || [];
  const pick = rows.find((r) => r.type === 'choice');
  return { title: d.title || kind, on: rows.find((r) => r.type === 'toggle'), pick, labels: (pick && pick.labels) || [], up: rows.find((r) => r.upload) };
}

// What Home shows: the video wins while its toggle is on (HomeVideo::Shown), then the picture.
function shown() {
  const v = parts('video'), p = parts('picture');
  return v.on && v.on.value ? 'video' : p.on && p.on.value ? 'picture' : 'none';
}
const current = (kind) => { const x = parts(kind); return x.pick ? x.labels[x.pick.value] || '' : ''; };

// One button row of a radio list; more = a chevron (it opens the next step).
const opt = (ic, t, s, on, tap, more) => h('button', { class: 'row tap', type: 'button', role: 'radio', 'aria-checked': String(on), onclick: tap },
  ic ? h('span', { class: 'ic' }, icon(ic)) : null,
  h('span', { class: 'tx' }, h('span', { class: 't', text: t }), s ? h('span', { class: 's', text: s }) : null),
  icon('check', 'i chk'), more ? icon('chev', 'i chev') : null);

export async function backgroundSheet() {
  try { await Promise.all(Object.values(PAGES).map(getPage)); } catch (e) { return toastErr(e); }
  const body = h('div', { class: 'bgsh' });
  let head = null, step = 'main';

  const set = async (kind, r, value) => {
    if (r && r.value !== value) await apply({ page: PAGES[kind], reload: () => getPage(PAGES[kind]).then(paint) }, r, { value });
  };
  // File first, then the toggles: the TV goes straight to the new look without showing the old file.
  const choose = async (kind, i) => {
    body.setAttribute('aria-busy', 'true');
    const v = parts('video'), p = parts('picture'), x = parts('particles');
    try {
      if (kind === 'video') { await set('video', v.pick, i); await set('video', v.on, true); }
      else if (kind === 'picture') { await set('picture', p.pick, i); await set('picture', p.on, true); await set('video', v.on, false); }
      else if (kind === 'none') { await set('video', v.on, false); await set('picture', p.on, false); }
      else if (i < 0) await set('particles', x.on, false);
      else { await set('particles', x.pick, i); await set('particles', x.on, true); }
    } catch (e) { toastErr(e); }
    body.removeAttribute('aria-busy');
    paint();
  };

  function main() {
    const now = shown(), x = parts('particles');
    return [
      h('div', { class: 'list opts', role: 'radiogroup', 'aria-label': t('bg.title') },
        ['video', 'picture'].map((k) => opt(ICONS[k], parts(k).title, current(k), now === k, () => go(k), true)),
        opt(ICONS.none, t('bg.none'), '', now === 'none', () => choose('none'))),
      x.on ? h('div', { class: 'list opts' }, opt(ICONS.particles, x.title, x.on.value ? current('particles') : t('common.off'), !!x.on.value, () => go('particles'), true)) : null,
    ];
  }

  // The Shell Menu's choices for one kind, then its upload card (an upload of video or picture is put on at once).
  function list(kind) {
    const x = parts(kind), on = kind === 'particles' ? !!(x.on && x.on.value) : shown() === kind;
    const items = x.labels.map((l, i) => opt(null, l, '', on && x.pick.value === i, () => choose(kind, i)));
    if (kind === 'particles') items.unshift(opt(null, t('common.off'), '', !on, () => choose(kind, -1)));
    const ctx = { page: PAGES[kind], reload: async (item) => {
      try { await getPage(PAGES[kind]); } catch (e) { return toastErr(e); }
      const i = item && kind !== 'particles' ? parts(kind).labels.indexOf(item.name) : -1;
      if (i >= 0) choose(kind, i); else paint();
    } };
    return [
      h('div', { class: 'crumb' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: () => go('main') }, icon('back'), t('bg.title'))),
      items.length ? h('div', { class: 'list opts', role: 'radiogroup', 'aria-label': x.title }, items)
        : h('p', { class: 'hint', text: kind === 'video' ? t('bg.no_videos') : t('bg.no_pictures') }),
      x.up ? uploadBlock(x.up.upload, ctx) : null,
    ];
  }

  function paint() {
    if (head) head.textContent = step === 'main' ? t('bg.sheet') : parts(step).title;
    clear(body, step === 'main' ? main() : list(step));
  }
  function go(next) {
    step = next;
    paint();
    const sb = body.closest('.sb');
    if (sb) sb.scrollTop = 0;
  }

  paint();
  return openSheet({ title: t('bg.sheet'), text: t('bg.text'), body,
    onOpen: (close, sheet) => { head = sheet.querySelector('.sh h2'); } });
}

// Own look (css/* belongs to the site's theme owner).
document.head.append(h('style', { text: `
.bgsh{display:flex;flex-direction:column;gap:.75rem;transition:opacity .2s}
.bgsh[aria-busy]{opacity:.6;pointer-events:none}
.bgsh>.crumb{margin-bottom:0}
.bgsh .opts .row .chev{margin-left:-.25rem}` }));
