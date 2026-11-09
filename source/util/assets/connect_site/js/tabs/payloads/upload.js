// Send an .elf from this device to the PS5 (raw body, XHR for progress). One card, kept across redraws.
// "Save on console" off = send only: the PS5 runs it once from a temp file and keeps nothing.
import { h, icon, clear, copyText } from '../../ui/dom.js';
import { t, fmtBytes, fmtPct } from '../../i18n.js';
import { chooseType } from './bigupload.js';
import { mainSwitch, setSwitch } from '../../ui/kit.js';
import { upload } from '../../api.js';
import { on } from '../../sse.js';
import { toast } from '../../ui/toast.js';
import { confirmSheet } from '../../ui/sheet.js';
import { requestApproval } from '../../ui/approve.js';
import { payloads, runStop, setAuto } from '../payloads.js';

const MAX = 64 * 1024 * 1024;
let card = null, input = null, pendingSend = null;
let keep = true; // on after every page load: send-only must be a deliberate choice

// Shared with the Plugins uploads: PRX/SPRX are PS5 ELF64 x86-64 files too.
export async function checkElf(file, exts = ['elf']) {
  if (!new RegExp('\\.(' + exts.join('|') + ')$', 'i').test(file.name)) return chooseType(exts);
  if (!file.size) return t('upload.empty');
  if (file.size > MAX) return t('upload.elf.too_big', { size: fmtBytes(file.size), max: '64 ' + t('units.MB') });
  const head = new Uint8Array(await file.slice(0, 20).arrayBuffer());
  if (head[0] !== 0x7f || head[1] !== 0x45 || head[2] !== 0x4c || head[3] !== 0x46) return t('upload.elf.not_elf');
  if (head[4] !== 2 || head[5] !== 1) return t('upload.elf.not_64');
  if (head[18] !== 0x3e || head[19] !== 0) return t('upload.elf.not_x64');
  return '';
}

const keepText = () => (keep ? t('upload.keep.on', { folder: '/data/AniketosHEN/payloads' }) : t('upload.keep.off'));

function idle() {
  card.removeAttribute('data-busy');
  const tip = h('p', { text: t('upload.elf.tip', { max: '64\u00a0' + t('units.MB') }) });
  const drop = h('label', { class: 'drop', for: 'elf-file' },
    h('span', { class: 'ic' }, icon('upload')),
    h('span', { class: 'tx' }, h('span', { class: 't', text: t('upload.elf.title') }), tip),
    h('span', { class: 'btn primary' }, icon('file'), t('common.choose_file')));
  const opt = mainSwitch({ label: t('upload.keep'), sub: keepText(), on: keep, onToggle: (next, sw) => {
    keep = next;
    setSwitch(sw, next);
    opt.querySelector('.s').textContent = keepText();
  } });
  opt.style.margin = '.75rem 0 0';
  for (const ev of ['dragenter', 'dragover']) drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.add('over'); });
  for (const ev of ['dragleave', 'drop']) drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.remove('over'); });
  drop.addEventListener('drop', (e) => { const f = e.dataTransfer.files[0]; if (f) start(f); });
  clear(card, drop, opt, input);
}

function failed(file, msg) {
  card.removeAttribute('data-busy');
  clear(card, h('div', { class: 'up' },
    h('div', { class: 'top' }, h('span', { class: 'ic' }, icon('alert')), h('div', { class: 'tx' }, h('p', { class: 't ell', text: file.name }), h('p', { class: 'hint err', style: { marginTop: '2px' }, text: msg }))),
    h('div', { class: 'acts' },
      h('button', { class: 'btn outline', type: 'button', onclick: () => input.click() }, icon('file'), t('common.choose_another')),
      h('button', { class: 'btn ghost', type: 'button', onclick: idle }, t('common.close')))), input);
}

// Send only: 202 {state:"starting"}; the launch result arrives as SSE `sent` {name, launched}.
function sentOnly(file, d) {
  card.removeAttribute('data-busy');
  const name = d.name || file.name;
  const ic = h('span', { class: 'ic' }, icon('play'));
  const st = h('p', { class: 'muted', style: { fontSize: '.875rem' }, text: t('upload.sent', { size: fmtBytes(file.size) }) });
  clear(card, h('div', { class: 'up' },
    h('div', { class: 'top' }, ic, h('div', { class: 'tx' }, h('p', { class: 't ell', text: name }), st)),
    shaBtn(d.sha256),
    h('div', { class: 'acts' }, h('button', { class: 'btn ghost', type: 'button', onclick: idle }, t('common.done')))), input);
  pendingSend = { name, ic, st, size: file.size };
}

on('sent', (e) => {
  const p = pendingSend;
  if (!p || e.name !== p.name || !p.st.isConnected) return;
  pendingSend = null;
  p.ic.replaceChildren(icon(e.launched ? 'check' : 'alert'));
  p.st.textContent = e.launched ? t('upload.sent.started', { size: fmtBytes(p.size) }) : t('upload.sent.failed');
});

const shaBtn = (sha) => (sha ? h('button', { class: 'mono muted', type: 'button', title: t('upload.sha.copy'), style: { fontSize: '.75rem', overflowWrap: 'anywhere', marginTop: '2px', textAlign: 'left' },
  onclick: async () => toast((await copyText(sha)) ? t('upload.sha.copied') : t('common.copy_failed'), 'ok') }, 'SHA-256 ' + sha) : null);

function done(file, item) {
  card.removeAttribute('data-busy');
  const p = item || {};
  clear(card, h('div', { class: 'up' },
    h('div', { class: 'top' }, h('span', { class: 'ic' }, icon('check')), h('div', { class: 'tx' },
      h('p', { class: 't ell', text: p.name || file.name }), h('p', { class: 'muted', style: { fontSize: '.875rem' }, text: t(p.replaced ? 'upload.replaced' : 'upload.saved', { size: fmtBytes(file.size) }) }))),
    shaBtn(p.sha256),
    h('div', { class: 'acts' },
      p.id ? h('button', { class: 'btn primary', type: 'button', onclick: () => { runStop(payloads.byId(p.id) || p, true); idle(); } }, icon('play'), t('payloads.run_now')) : null,
      p.id ? h('button', { class: 'btn outline', type: 'button', onclick: () => { const x = payloads.byId(p.id); if (x) setAuto(x, { autostart: true }); toast(t('upload.autostart.toast'), 'ok'); idle(); } }, icon('sparkles'), t('payloads.seg.autostart')) : null,
      h('button', { class: 'btn ghost', type: 'button', onclick: idle }, t('common.done')))), input);
}

async function start(file) {
  const bad = await checkElf(file);
  if (bad) return failed(file, bad);
  send(file, false, keep);
}

async function send(file, replace, save) {
  card.setAttribute('data-busy', '');
  const bar = h('i');
  const pct = h('span', { class: 'mono', text: fmtPct(0) });
  const sub = h('p', { class: 'muted', style: { fontSize: '.875rem' }, text: t('common.of', { done: 0, total: fmtBytes(file.size) }) });
  clear(card, h('div', { class: 'up' },
    h('div', { class: 'top' }, h('span', { class: 'ic' }, icon('upload')), h('div', { class: 'tx' }, h('p', { class: 't ell', text: file.name }), sub), pct),
    h('div', { class: 'prog' }, bar),
    h('div', { class: 'acts' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: () => upload.current && upload.current.abort() }, icon('x'), t('common.cancel')))), input);
  try {
    const item = await upload(save ? '/payloads' : '/payloads?save=0', file, replace ? { 'X-Replace': '1' } : null, (f) => {
      bar.style.transform = `scaleX(${f})`;
      pct.textContent = fmtPct(f);
      sub.textContent = f >= 1 ? t('upload.checking') : t('common.of', { done: fmtBytes(file.size * f), total: fmtBytes(file.size) });
    });
    if (!save) { sentOnly(file, item || {}); toast(t('upload.sent.toast', { name: file.name }), 'ok'); return; }
    await payloads.reload();
    done(file, item);
    toast(t('upload.sent.toast', { name: file.name }), 'ok');
  } catch (e) {
    if (e.code === 'approval_required') {
      if (await requestApproval(t('upload.reason.send'))) return send(file, replace, save);
      return failed(file, t('errors.not_approved'));
    }
    if (e.code === 'exists' && !replace) {
      const ok = await confirmSheet({ title: t('upload.replace.title'), text: t('upload.replace.text', { name: file.name }), ok: t('common.replace'), danger: true });
      return ok ? send(file, true, save) : idle();
    }
    if (e.code === 'aborted') return idle();
    failed(file, e.message);
  }
}

export function uploadCard() {
  if (!card) {
    input = h('input', { id: 'elf-file', type: 'file', accept: '.elf,application/x-elf,application/octet-stream', class: 'sr', onchange: () => {
      const f = input.files[0];
      input.value = '';
      if (f) start(f);
    } });
    card = h('div', { class: 'upcard' });
    idle();
  }
  return card;
}
