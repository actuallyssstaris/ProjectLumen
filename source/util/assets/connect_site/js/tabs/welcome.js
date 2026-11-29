// First-run setup, opened by the "Lumen Setup" home-screen tile. Route: #/welcome
// Each choice goes through the same Toolbox rows the TV uses, so ShellUI keeps its settings in step.
import { h, icon, clear } from '../ui/dom.js';
import { t } from '../i18n.js';
import { get, post, enc } from '../api.js';

let host = null, step = 0, from = '', status = null;
const picks = { cheats: true, patches: false, music: false, web: true, tailscale: false };

const FEATURES = [
  ['cheats', 'sparkles'],
  ['patches', 'wrench'],
  ['music', 'volume'],
  ['web', 'phone'],
  ['tailscale', 'globe'],
];

const press = (res, id, value = '') => post(`/toolbox/pages/${enc(res)}/rows/${enc(id)}`, { value: String(value) });

// What each choice does when it is on.
const ACTIONS = {
  cheats: () => post('/cheats/sync'),
  patches: async () => { await press('patches.xml', 'id_mods_engine_get'); await press('patches.xml', 'id_download_patches'); },
  music: () => press('music.xml', 'id_music_get'),
  web: () => press('connect.xml', 'id_connect_server', '1'),
  tailscale: () => press('tailscale.xml', 'id_ts_enabled', '1'),
};

function dots() {
  return h('div', { class: 'ob-dots', 'aria-hidden': 'true' }, [0, 1, 2].map((i) => h('i', { class: i === step ? 'on' : i < step ? 'done' : '' })));
}

function card(...kids) {
  return h('div', { class: 'ob-card' }, ...kids);
}

function next() { step += 1; paint(); }

function hello() {
  return card(
    h('div', { class: 'ob-mark' }, h('img', { src: '/icons/icon-192.png', alt: '' })),
    h('h1', { class: 'ob-title', text: t('welcome.title') }),
    h('p', { class: 'ob-text', text: t('welcome.lead') }),
    h('button', { class: 'btn primary ob-go', type: 'button', autofocus: true, onclick: next }, t('welcome.start'), icon('chev')));
}

function choice(id, title, sub, enabled) {
  const on = from === id;
  return h('button', { class: 'ob-pick' + (on ? ' on' : ''), type: 'button', disabled: !enabled, 'aria-pressed': String(on),
    onclick: () => { from = id; paint(); } },
  h('span', { class: 'ob-radio' }), h('span', { class: 'tx' }, h('span', { class: 't', text: title }), h('span', { class: 's', text: sub })));
}

function bring() {
  const s = status || {};
  return card(
    h('h1', { class: 'ob-title', text: t('welcome.import.title') }),
    h('p', { class: 'ob-text', text: t('welcome.import.lead') }),
    h('div', { class: 'ob-list' },
      choice('onionhen', t('welcome.import.onionhen'), t(s.onionhen ? 'welcome.import.found' : 'welcome.import.missing'), s.onionhen),
      choice('aniketos', t('welcome.import.previous'), t(s.aniketos ? 'welcome.import.found' : 'welcome.import.missing'), s.aniketos),
      choice('', t('welcome.import.fresh'), t('welcome.import.fresh.sub'), true)),
    h('button', { class: 'btn primary ob-go', type: 'button', onclick: next }, t('welcome.next'), icon('chev')));
}

function feature([id, ic]) {
  const on = picks[id];
  return h('button', { class: 'ob-feat' + (on ? ' on' : ''), type: 'button', 'aria-pressed': String(on),
    onclick: () => { picks[id] = !picks[id]; paint(); } },
  h('span', { class: 'ic' }, icon(ic)),
  h('span', { class: 'tx' }, h('span', { class: 't', text: t('welcome.f.' + id) }), h('span', { class: 's', text: t('welcome.f.' + id + '.sub') })),
  h('span', { class: 'ob-check' }, on ? icon('check') : null));
}

function features() {
  return card(
    h('h1', { class: 'ob-title', text: t('welcome.features.title') }),
    h('p', { class: 'ob-text', text: t('welcome.features.lead') }),
    h('div', { class: 'ob-grid' }, FEATURES.map(feature)),
    h('button', { class: 'btn primary ob-go', type: 'button', onclick: apply }, t('welcome.finish'), icon('check')));
}

function working(lines) {
  return card(
    h('div', { class: 'ob-spin', 'aria-hidden': 'true' }),
    h('h1', { class: 'ob-title', text: t('welcome.working') }),
    h('ul', { class: 'ob-steps' }, lines.map(([text, state]) => h('li', { class: state }, state === 'done' ? icon('check') : state === 'fail' ? icon('x') : h('i'), h('span', { text })))));
}

function done() {
  return card(
    h('div', { class: 'ob-mark big' }, icon('check')),
    h('h1', { class: 'ob-title', text: t('welcome.done.title') }),
    h('p', { class: 'ob-text', text: t('welcome.done.lead') }));
}

async function apply() {
  const chosen = FEATURES.map(([id]) => id).filter((id) => picks[id]);
  const lines = chosen.map((id) => [t('welcome.f.' + id), 'run']);
  clear(host, working(lines));
  for (let i = 0; i < chosen.length; i++) {
    try { await ACTIONS[chosen[i]](); lines[i][1] = 'done'; } catch { lines[i][1] = 'fail'; }
    clear(host, working(lines));
  }
  try { await post('/onboarding/finish', { import: from }); } catch { /* the tile swap is best effort */ }
  clear(host, done());
}

function paint() {
  if (!host) return;
  const view = step === 0 ? hello() : step === 1 ? bring() : features();
  clear(host, dots(), view);
  const go = host.querySelector('.ob-go');
  if (go) go.focus({ preventScroll: true });
}

export default {
  id: 'welcome', icon: 'sparkles', hidden: true,
  mount(el) {
    host = h('div', { class: 'ob' });
    clear(el, host);
    get('/onboarding').then((s) => { status = s; if (step === 1) paint(); }).catch(() => {});
    paint();
  },
  route() { document.documentElement.classList.add('onboarding'); },
  leave() { document.documentElement.classList.remove('onboarding'); },
};
