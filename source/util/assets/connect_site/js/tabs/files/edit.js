// The text editor: one textarea in a full-screen layer. Saving replaces the file on the console only while it is still
// the one loaded (POST /files/text answers 409 "changed" otherwise), so nothing written meanwhile is lost.
import { h, icon } from '../../ui/dom.js';
import { t } from '../../i18n.js';
import { get, enc } from '../../api.js';
import { toast, toastErr } from '../../ui/toast.js';
import { confirmSheet } from '../../ui/sheet.js';
import { fi, fmtBytes } from './kinds.js';
import { asked, saveText } from './ops.js';

const MAX = 1048576; // the console's limit for one text

export async function editText(e) {
  let d;
  try { d = await asked(() => get('/files/text?path=' + enc(e.path) + '&max=' + MAX)); } catch (err) { return toastErr(err); }
  if (d.encoding === 'binary' || d.truncated) return toast(t('files.edit.cant'), 'err', 4200);
  const crlf = d.text.includes('\r\n'); // a textarea keeps "\n" only: the file's own line ends go back on save
  let was = { size: d.size, mtime: d.mtime }, busy = false, asking = false;
  const ta = h('textarea', { class: 'fm-pv-txt fm-edit', spellcheck: 'false', autocapitalize: 'off', autocomplete: 'off', autocorrect: 'off', 'aria-label': e.name });
  ta.value = d.text;
  let clean = ta.value;
  const dirty = () => ta.value !== clean;
  const sub = h('p', { class: 's' });
  const save = h('button', { class: 'btn primary sm', type: 'button' }, fi('save'), h('span', { text: t('common.save') }));
  const sync = () => { save.disabled = busy || !dirty(); sub.textContent = fmtBytes(new Blob([ta.value]).size) + (dirty() ? ' · ' + t('files.edit.unsaved') : ''); };
  const run = async () => {
    if (busy || !dirty()) return;
    const shown = ta.value, text = crlf ? shown.replace(/\n/g, '\r\n') : shown;
    if (new Blob([text]).size > MAX) return toast(t('files.edit.cant'), 'err', 4200);
    busy = true; sync();
    const r = await saveText(e.path, text, was);
    busy = false;
    if (r) { was = r; clean = shown; toast(t('files.edit.saved'), 'ok'); }
    sync();
  };
  const close = async () => {
    if (asking) return;
    asking = true;
    const stay = dirty() && !(await confirmSheet({ title: t('files.edit.discard.title'), text: t('files.edit.discard.text', { name: e.name }), ok: t('files.edit.discard.ok'), danger: true }));
    asking = false;
    if (stay) return;
    layer.classList.remove('on');
    document.removeEventListener('keydown', onKey);
    document.body.style.overflow = '';
    setTimeout(() => layer.remove(), 260);
  };
  const onKey = (ev) => {
    if (ev.key === 'Escape') { ev.preventDefault(); close(); }
    else if ((ev.ctrlKey || ev.metaKey) && ev.key.toLowerCase() === 's') { ev.preventDefault(); run(); }
  };
  save.onclick = run;
  ta.addEventListener('input', sync);
  const layer = h('div', { class: 'fm-full', role: 'dialog', 'aria-modal': 'true', 'aria-label': t('files.act.edit') + ': ' + e.name },
    h('div', { class: 'fm-full-top' },
      h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('common.close'), onclick: close }, icon('x')),
      h('div', { class: 'tx' }, h('p', { class: 't', text: e.name }), sub), save),
    h('div', { class: 'fm-full-body txt' }, ta));
  sync();
  document.body.append(layer);
  document.body.style.overflow = 'hidden';
  document.addEventListener('keydown', onKey);
  requestAnimationFrame(() => requestAnimationFrame(() => { layer.classList.add('on'); ta.focus(); }));
}
