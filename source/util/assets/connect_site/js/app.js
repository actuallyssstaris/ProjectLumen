// Entry: boot (health -> session -> PIN), nav, tab views, live connection state.
import { t } from './i18n.js'; // first: the language loads before any other module runs
import './theme.js';
import { h, icon, $, clear } from './ui/dom.js';
import { lineIcon } from './ui/icons.js';
import { get, post } from './api.js';
import { store } from './store.js';
import * as sse from './sse.js';
import { current, onRoute, start, go } from './router.js';
import { showLock } from './ui/pin.js';
import { mountLiveStrip } from './ui/livestrip.js';
import { mountConsoleSwitch } from './ui/consoles.js';
import consoleTab, { powerSheet } from './tabs/console.js';
import payloads from './tabs/payloads.js';
import toolbox from './tabs/toolbox.js';
import shellmenu from './tabs/shellmenu.js';
import logs from './tabs/logs.js';

const TABS = [consoleTab, payloads, toolbox, shellmenu, logs];
const views = new Map();
let active = null;

function buildNav() {
  const top = $('#tabs'), bar = $('#bar .in');
  for (const tb of TABS) {
    top.append(h('a', { href: '#/' + tb.id, 'data-t': tb.id }, lineIcon(tb.icon), t('tab.' + tb.id)));
    bar.append(h('a', { href: '#/' + tb.id, 'data-t': tb.id }, lineIcon(tb.icon), h('span', { text: t('tab.' + tb.id + '.short') })));
  }
  // Tapping the active tab again goes back to its first page, like native tab bars.
  for (const a of document.querySelectorAll('[data-t]')) {
    a.addEventListener('click', (e) => {
      const r = current();
      if (r.tab === a.dataset.t && r.rest.length) { e.preventDefault(); location.hash = '#/' + r.tab; }
      else if (r.tab === a.dataset.t) { e.preventDefault(); window.scrollTo({ top: 0, behavior: 'smooth' }); }
    });
  }
}

// Scroll position per route, so going back to a tab or a parent page lands where you left it.
const scrolls = new Map();
let shown = '';
if ('scrollRestoration' in history) history.scrollRestoration = 'manual';

function show(r, dir) {
  const tab = TABS.find((x) => x.id === r.tab) || TABS[0];
  if (shown) scrolls.set(shown, window.scrollY);
  shown = [tab.id, ...r.rest].join('/');
  for (const a of document.querySelectorAll('[data-t]')) {
    const on = a.dataset.t === tab.id;
    a.classList.toggle('on', on);
    if (on) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current');
  }
  if (!views.has(tab.id)) {
    const el = h('section', { class: 'view', 'aria-label': t('tab.' + tab.id) });
    $('#views').append(el);
    views.set(tab.id, el);
    tab.mount(el);
  }
  const el = views.get(tab.id);
  if (active !== tab) {
    if (active) { active.leave && active.leave(); views.get(active.id).classList.remove('on'); }
    el.classList.add('on');
    active = tab;
    document.title = t('tab.' + tab.id) + ' · AniketosHEN';
  }
  tab.route(r.rest, dir);
  window.scrollTo(0, scrolls.get(shown) || 0);
  // Only moving inside a tab slides, and it slides the tab's page holder once: a skeleton swapped for the data
  // mid-slide does not start a second slide. Tab switches and first paint show the page as it is.
  const stage = el.querySelector('.stage');
  if (stage && (dir === 'fwd' || dir === 'back')) {
    stage.animate([{ opacity: 0, transform: `translateX(${(dir === 'back' ? -18 : 18) * (document.dir === 'rtl' ? -1 : 1)}px)` }, { opacity: 1, transform: 'none' }],
      { duration: 260, easing: 'cubic-bezier(.2,.8,.2,1)' });
  }
}

// Connection state lives in a thin banner; nothing shows while all is well.
function paintStatus() {
  const conn = store.get('conn');
  const b = $('#banner');
  const shellDown = conn === 'online' && !store.get('shellui');
  const text = conn === 'offline' ? t('app.banner.offline')
    : shellDown ? t('app.banner.shell_busy') : '';
  if (!text) { b.hidden = true; return; }
  clear(b, h('div', { class: 'banner' }, h('div', { class: 'wrap' }, icon(shellDown ? 'tv' : 'wifi'), h('span', { text }))));
  b.hidden = false;
}

async function boot() {
  let health;
  try {
    health = await get('/health');
  } catch {
    store.set('conn', 'offline');
    clear($('#views'), h('div', { id: 'boot' }, h('span', { class: 'word', text: 'Aniketos' }), h('p', { class: 'eyebrow', text: t('app.boot.unreachable') })));
    setTimeout(boot, 3000);
    return;
  }
  store.set('health', health);
  store.set('shellui', health.shellui !== false);
  try {
    let s = await get('/session');
    // Without a PIN the console still hands out a session: a TV approval binds to it.
    if (!s.session && !health.pin) { await post('/session', {}); s = await get('/session'); }
    if (health.pin && !s.authed) { showLock(boot); return; }
    store.set('session', s);
  } catch (e) {
    if (e.status === 401) { showLock(boot); return; }
  }
  const b = $('#boot');
  if (b) b.remove();
  sse.connect();
  if (!views.size) { onRoute(show); start(); }
}

store.on('conn', paintStatus);
store.on('shellui', paintStatus);
store.on('locked', (v) => {
  if (!v) return;
  sse.disconnect();
  store.set('locked', false);
  showLock(boot);
});
document.addEventListener('visibilitychange', () => {
  // Phones kill the stream in the background; reconnect at once when the app comes back.
  if (document.visibilityState === 'visible' && store.get('conn') !== 'online' && views.size) sse.connect();
});

buildNav();
// desktop navbar's right end: the same Settings & About and Power as the Console hero (which hides them there)
$('#hacts').append(...[['settings', t('console.about.title'), () => go('console', 'about')], ['power', t('console.power.title'), powerSheet]].map(([ic, label, onclick]) =>
  h('button', { class: 'btn outline icon', type: 'button', 'aria-label': label, title: label, onclick }, icon(ic))));
// index.html's own text (empty there, so nothing shows in English first)
$('#boot .eyebrow').textContent = t('app.boot.connecting');
for (const n of document.querySelectorAll('[data-aria]')) n.setAttribute('aria-label', t(n.dataset.aria));
mountLiveStrip($('#hstats')); // phones: the strip under the word
mountLiveStrip($('#fstats')); // desktop: the pill at the bottom (layout.css)
mountConsoleSwitch($('.brand'));
paintStatus();
boot();
