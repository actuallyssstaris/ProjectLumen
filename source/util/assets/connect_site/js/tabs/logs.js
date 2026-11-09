// Logs: HEN log files (allow-listed by the console), tail, filter, follow, copy, save.
import { h, icon, clear, errorState, empty, copyText, skeletonRows } from '../ui/dom.js';
import { t, has, fmtBytes, fmtNum } from '../i18n.js';
import { get, enc } from '../api.js';
import { go } from '../router.js';
import { toast } from '../ui/toast.js';
import { chooseSheet } from '../ui/sheet.js';
import { pageHead } from '../ui/kit.js';

let root, list = null, name = null, text = '', tail = 65536, follow = false, timer = 0, filter = '';
let chips, pre, meta, followBtn, tailBtn, search;

const TAILS = [16384, 65536, 262144]; // bytes; the console sends at most 256 KB
const tailLabel = (n) => t('logs.tail', { size: fmtNum(n / 1024) + ' ' + t('units.KB') });
const logName = (n) => (has('logs.name.' + n) ? t('logs.name.' + n) : n); // hen, util, shellui, crash, util_crash

function paintText() {
  const atBottom = pre.scrollHeight - pre.scrollTop - pre.clientHeight < 40;
  const q = filter.trim().toLowerCase();
  const lines = text.split('\n');
  const frag = document.createDocumentFragment();
  let shown = 0;
  for (const line of lines) {
    if (q && !line.toLowerCase().includes(q)) continue;
    shown++;
    const cls = /\b(ERROR|ERR|FATAL|PANIC)\b|\[E\]/i.test(line) ? 'e' : /\b(WARN|WARNING)\b|\[W\]/i.test(line) ? 'w' : '';
    const span = document.createElement('span');
    if (cls) span.className = cls;
    if (q) {
      const i = line.toLowerCase().indexOf(q);
      span.append(line.slice(0, i), h('mark', { text: line.slice(i, i + q.length) }), line.slice(i + q.length));
    } else span.textContent = line;
    frag.append(span, '\n');
  }
  pre.replaceChildren(frag);
  if (q && !shown) pre.replaceChildren(h('span', { class: 'muted', text: t('logs.no_match', { q: filter }) }));
  if (atBottom || !pre.dataset.seen) { pre.scrollTop = pre.scrollHeight; pre.dataset.seen = '1'; }
}

async function loadText(quiet) {
  if (!name) return;
  if (!quiet) { pre.replaceChildren(...Array.from({ length: 10 }, (_, i) => h('span', { class: 'sk ln', style: { display: 'block', margin: '.375rem 0', width: 30 + ((i * 23) % 60) + '%' } }))); delete pre.dataset.seen; }
  try {
    const d = await get(`/logs/${enc(name)}?tail=${tail}`);
    text = d.text || '';
    meta.textContent = fmtBytes(d.size) + (d.truncated ? ' · ' + t('logs.truncated') : '');
    paintText();
  } catch (e) {
    if (!quiet) pre.replaceChildren(h('span', { class: 'e', text: e.message }));
  }
}

function setFollow(v) {
  follow = v;
  followBtn.setAttribute('aria-pressed', String(v));
  followBtn.classList.toggle('primary', v);
  followBtn.classList.toggle('outline', !v);
  clearInterval(timer);
  if (v) timer = setInterval(() => { if (root.classList.contains('on') && document.visibilityState === 'visible') loadText(true); }, 2500);
}

function paintChips() {
  chips.replaceChildren(...list.map((l) => h('button', { class: 'chip', type: 'button', role: 'tab', 'aria-selected': String(l.name === name), onclick: () => go('logs', l.name) }, logName(l.name))));
}

function save() {
  const a = h('a', { href: URL.createObjectURL(new Blob([text], { type: 'text/plain' })), download: name.replace(/[^\w.-]/g, '_') });
  document.body.append(a);
  a.click();
  setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
}

function shell() {
  chips = h('div', { class: 'chips', role: 'tablist' });
  pre = h('pre', { class: 'log', tabindex: '0', 'aria-label': t('logs.text') });
  meta = h('span', { class: 'muted mono', style: { fontSize: '.8125rem' } });
  search = h('input', { class: 'field', type: 'search', placeholder: t('logs.filter'), 'aria-label': t('logs.filter'), oninput: () => { filter = search.value; paintText(); } });
  followBtn = h('button', { class: 'btn outline', type: 'button', 'aria-pressed': 'false', onclick: () => setFollow(!follow) }, icon('arrowdown'), t('logs.follow'));
  tailBtn = h('button', { class: 'btn outline', type: 'button', onclick: async () => {
    const v = await chooseSheet({ title: t('logs.tail.title'), text: t('logs.tail.text'), options: TAILS.map((n) => ({ label: tailLabel(n), value: n })), value: tail });
    if (v === undefined) return;
    tail = v;
    tailBtn.lastChild.textContent = tailLabel(tail);
    loadText();
  } }, icon('scroll'), h('span', { text: tailLabel(tail) }));
  clear(root,
    pageHead({ title: t('tab.logs'), sub: t('logs.sub') }),
    chips,
    h('div', { class: 'logbar' }, search, tailBtn, followBtn,
      h('button', { class: 'btn outline icon', type: 'button', 'aria-label': t('logs.reload'), title: t('logs.reload'), onclick: () => loadText() }, icon('refresh')),
      h('button', { class: 'btn outline icon', type: 'button', 'aria-label': t('common.copy'), title: t('common.copy'), onclick: async () => toast((await copyText(text)) ? t('logs.copied') : t('common.copy_failed'), 'ok') }, icon('copy')),
      h('button', { class: 'btn outline icon', type: 'button', 'aria-label': t('logs.save'), title: t('logs.save'), onclick: save }, icon('download'))),
    pre,
    h('p', { style: { marginTop: '.5rem', display: 'flex', flexWrap: 'wrap', justifyContent: 'space-between', gap: '.25rem .75rem' } }, meta,
      h('span', { class: 'muted', style: { fontSize: '.8125rem' }, text: t('logs.redacted') })));
}

async function init(rest) {
  clear(root, pageHead({ title: t('tab.logs'), sub: t('logs.sub') }), skeletonRows(4, false));
  try { list = await get('/logs'); } catch (e) { clear(root, errorState(e, () => init(rest))); return; }
  if (!list.length) { clear(root, empty('scroll', t('logs.empty'), t('logs.empty.text'))); return; }
  shell();
  open(rest);
}

function open(rest) {
  const want = rest[0] && list.some((l) => l.name === rest[0]) ? rest[0] : list[0].name;
  if (want === name && pre.isConnected) return;
  name = want;
  paintChips();
  loadText();
}

export default {
  id: 'logs', icon: 'scroll',
  mount(el) { root = el; },
  route(rest) { if (!list) init(rest); else open(rest); },
  leave() { if (followBtn) setFollow(false); },
};
