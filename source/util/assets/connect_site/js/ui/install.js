// "Install app" sheet: step by step for Android (Chrome, Samsung Internet, Firefox), iPhone/iPad and computers.
import { h, icon, clear } from './dom.js';
import { openSheet } from './sheet.js';
import { stepIcon } from './kit.js';
import { t, tn } from '../i18n.js';

let deferred = null; // Chrome's install prompt, only offered on secure origins
window.addEventListener('beforeinstallprompt', (e) => { e.preventDefault(); deferred = e; });

export const isStandalone = () => matchMedia('(display-mode: standalone)').matches || navigator.standalone === true;

function platform() {
  const ua = navigator.userAgent;
  if (/iPhone|iPad|iPod/.test(ua) || (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1)) return 'ios';
  if (/Android/.test(ua)) return 'android';
  return 'desktop';
}

const k = (ic) => h('span', { class: 'k' }, icon(ic));
// One step: its text from install.<key>, <b> for the names in the browser's menu, {dots} etc. for its buttons.
const li = (ic, key) => h('li', null, stepIcon(ic), h('span', null, ...tn('install.' + key, { dots: k('dots'), bars: k('bars'), share: k('share'), ellipsis: k('ellipsis'), plusbox: k('plusbox') })));
const hdr = (text) => h('p', { class: 'hdr', text });

const GUIDES = {
  android: () => [
    hdr('Chrome'),
    h('ol', { class: 'steps' }, li('globe', 'android.open'), li('pointer', 'android.menu'), li('plusbox', 'android.add'), li('download', 'android.install'),
      li('pointer', 'android.confirm'), li('phone', 'android.start')),
    hdr('Samsung Internet'),
    h('ol', { class: 'steps' }, li('pointer', 'samsung.menu'), li('plusbox', 'samsung.add')),
    hdr('Firefox'),
    h('ol', { class: 'steps' }, li('plusbox', 'firefox.add')),
    h('p', { class: 'note' }, ...tn('install.android.shortcut')),
  ],
  ios: () => [
    hdr('Safari'),
    h('ol', { class: 'steps' }, li('compass', 'ios.open'), li('share', 'ios.share'), li('plusbox', 'ios.add'), li('pointer', 'ios.webapp'), li('phone', 'ios.start')),
  ],
  desktop: () => [
    hdr(t('install.desktop.chrome')),
    h('ol', { class: 'steps' }, li('mousepointer', 'desktop.menu'), li('download', 'desktop.install'), li('appwindow', 'desktop.done')),
    hdr(t('install.desktop.safari')),
    h('ol', { class: 'steps' }, li('plusbox', 'desktop.safari.add')),
  ],
};

export function openInstall() {
  let cur = platform();
  const body = h('div');
  const seg = h('div', { class: 'seg', role: 'tablist' });
  const tabs = [['android', 'Android'], ['ios', t('install.tab.ios')], ['desktop', t('install.tab.desktop')]];
  const draw = () => {
    seg.replaceChildren(...tabs.map(([id, label]) => h('button', { type: 'button', role: 'tab', 'aria-selected': String(id === cur), onclick: () => { cur = id; draw(); } }, label)));
    clear(body, seg,
      deferred ? h('button', { class: 'btn primary block lg', type: 'button', style: { marginBottom: '1rem' }, onclick: async () => { deferred.prompt(); deferred = null; } }, icon('download'), t('install.now')) : null,
      ...GUIDES[cur](),
      h('p', { class: 'note' }, ...tn('install.tip', { host: h('b', { text: location.host }) })));
  };
  draw();
  return openSheet({ title: t('install.title'), text: t('install.text'), body,
    actions: [{ label: t('common.done'), cls: 'primary', value: true }] });
}
