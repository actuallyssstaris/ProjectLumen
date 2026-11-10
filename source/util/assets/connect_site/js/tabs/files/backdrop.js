// Desktop dressing of the Files tab: the console's Home wallpaper (video or picture, as on the Home page) in the
// frame around the explorer, and the signed-in account at the foot of the sidebar. Phones get neither: a video
// behind a long list is what made iPhone Safari run out of memory.
import { h, clear } from '../../ui/dom.js';
import { t } from '../../i18n.js';
import { get } from '../../api.js';
import { on } from '../../sse.js';
import { requestApproval } from '../../ui/approve.js';

const desktop = matchMedia('(min-width: 900px)');
const reduced = matchMedia('(prefers-reduced-motion: reduce)');

// --- wallpaper ----------------------------------------------------------------------------------------------------

export function mountWall(view) {
  const wall = h('div', { class: 'fm-wall', 'aria-hidden': 'true' });
  view.prepend(wall);
  let key = '';
  let shown = false;
  const video = () => wall.querySelector('video');
  const sync = () => {
    const v = video();
    if (!v) return;
    if (shown && desktop.matches && !document.hidden && !reduced.matches) v.play().catch(() => { /* the first frame stays */ });
    else v.pause();
  };
  const set = (look) => {
    const b = look && look.background;
    const media = b && (b.kind === 'video' || b.kind === 'picture') && b.url ? b : null;
    const k = media ? media.kind + media.url : '';
    if (k === key) return;
    key = k;
    const old = [...wall.children];
    old.forEach((o) => { o.classList.remove('on'); if (o.pause) o.pause(); setTimeout(() => o.remove(), 600); });
    if (!media || !desktop.matches) return;
    let m;
    if (media.kind === 'video') {
      m = h('video', { class: 'm', muted: true, loop: true, playsinline: true, preload: 'auto', disablepictureinpicture: true });
      m.muted = m.defaultMuted = true;
      m.addEventListener('loadeddata', () => m.classList.add('on'), { once: true });
      m.src = media.url;
    } else {
      m = h('img', { class: 'm', alt: '', decoding: 'async', src: media.url });
      m.addEventListener('load', () => m.classList.add('on'), { once: true });
    }
    m.addEventListener('error', () => m.remove(), { once: true });
    wall.append(m);
    sync();
  };
  const load = () => { if (desktop.matches) get('/console/look').then(set, () => { /* plain frame */ }); };
  on('look', (d) => (d && d.background ? set(d) : load()));
  on('resync', load);
  desktop.addEventListener('change', () => { key = ''; load(); });
  document.addEventListener('visibilitychange', sync);
  reduced.addEventListener('change', sync);
  load();
  // the tab shows or hides: only a visible frame plays
  return { show(on) { shown = on; sync(); } };
}

// --- account card -------------------------------------------------------------------------------------------------

export function mountMe(side) {
  const pic = h('span', { class: 'fm-me-pic' });
  const name = h('span', { class: 'fm-me-n' });
  const sub = h('span', { class: 'fm-me-s' });
  const card = h('div', { class: 'fm-me' }, pic, h('span', { class: 'fm-me-tx' }, name, sub));
  side.append(card);
  const silhouette = () => h('span', { class: 'fm-me-sil', 'aria-hidden': 'true' });
  const paint = (a) => {
    clear(pic, a && a.avatar_url ? h('img', { alt: '', decoding: 'async', src: a.avatar_url, onerror: (e) => e.target.replaceWith(silhouette()) }) : silhouette());
    if (a) {
      name.textContent = a.name || t('hero.user');
      sub.textContent = a.system_name || '';
      card.classList.remove('locked');
      return;
    }
    name.textContent = t('hero.user');
    clear(sub, h('button', { class: 'fm-me-show', type: 'button', onclick: async () => { if (await requestApproval(t('approve.reason.account'))) load(); } }, t('hero.account.show')));
    card.classList.add('locked');
  };
  const load = () => { if (desktop.matches) get('/console/account').then(paint, () => paint(null)); };
  on('account', load);
  on('approval', (d) => { if (d && d.state === 'allowed') load(); });
  on('resync', load);
  desktop.addEventListener('change', load);
  load();
}
