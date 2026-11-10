// Preview: pictures, video, audio, text/logs/JSON (monospace) and the file's details. Desktop draws it in the side panel,
// phones in a full-screen layer.
import { h, icon, clear, copyText } from '../../ui/dom.js';
import { t, fmtDate, fmtNum } from '../../i18n.js';
import { get, enc } from '../../api.js';
import { toast } from '../../ui/toast.js';
import { kindOf, kindIcon, fi, fmtBytes } from './kinds.js';
import { fileUrl, base, asked } from './ops.js';

const mode = (m) => (m == null ? '' : (m & 0o777).toString(8).padStart(3, '0'));

// The picture / player / text for one file entry (with .path); '' kinds get the big type icon.
export function media(e, { big } = {}) {
  const k = kindOf(e);
  const icoBox = () => h('div', { class: 'fm-pv-ico' }, kindIcon(e));
  if (e.type !== 'file') return icoBox();
  if (k.preview === 'image') {
    const box = h('div', { class: 'fm-pv-img sk' });
    const img = h('img', { src: fileUrl(e.path, true), alt: e.name, decoding: 'async' });
    img.addEventListener('load', () => box.classList.remove('sk'), { once: true });
    img.addEventListener('error', () => box.replaceWith(icoBox()), { once: true });
    box.append(img);
    return box;
  }
  if (k.preview === 'video') return h('video', { class: 'fm-pv-vid', src: fileUrl(e.path, true), controls: true, preload: 'metadata', playsinline: true });
  if (k.preview === 'audio') return h('div', { class: 'fm-pv-aud' }, h('div', { class: 'fm-pv-ico' }, kindIcon(e)), h('audio', { src: fileUrl(e.path, true), controls: true, preload: 'none' }));
  if (k.preview === 'text') {
    const pre = h('pre', { class: 'fm-pv-txt' + (big ? ' big' : ''), tabindex: '0' }, Array.from({ length: 8 }, (_, i) => h('span', { class: 'sk ln', style: { display: 'block', margin: '.375rem 0', width: 30 + ((i * 23) % 60) + '%' } })));
    asked(() => get('/files/text?path=' + enc(e.path) + '&max=' + (big ? 262144 : 65536))).then((d) => {
      if (d.encoding === 'binary') { pre.replaceWith(h('div', { class: 'fm-pv-ico' }, kindIcon(e), h('p', { class: 'muted', text: t('files.pv.binary') }))); return; }
      let text = d.text;
      if (/\.json$/i.test(e.name)) { try { text = JSON.stringify(JSON.parse(text), null, 2); } catch { /* keep as it is */ } }
      pre.textContent = text || t('files.pv.empty');
      if (d.truncated) pre.append(h('span', { class: 'cut', text: '\n' + t('files.pv.truncated') }));
    }).catch((err) => { pre.textContent = err.message; });
    return pre;
  }
  return h('div', { class: 'fm-pv-ico' }, kindIcon(e), k.preview === 'pdf' ? h('a', { class: 'btn outline sm', href: fileUrl(e.path, true), target: '_blank', rel: 'noopener' }, icon('eye'), t('files.pv.open')) : null);
}

export function details(e, extra) {
  const k = kindOf(e);
  const dl = h('dl', { class: 'fm-kv' });
  const add = (label, v, cls) => { if (v !== '' && v != null) dl.append(h('dt', { text: label }), h('dd', { class: cls || null, text: String(v) })); };
  add(t('files.col.kind'), k.label);
  if (e.type === 'file') add(t('files.col.size'), fmtBytes(e.size) + (e.size >= 1024 ? ' (' + fmtNum(e.size) + ' B)' : ''));
  if (extra && extra.items != null) add(t('files.pv.items'), fmtNum(extra.items));
  if (extra && extra.size && e.type === 'dir') add(t('files.col.size'), fmtBytes(extra.size));
  add(t('files.col.date'), fmtDate(e.mtime));
  add(t('files.pv.mode'), mode(e.mode), 'mono');
  const path = h('dd', { class: 'mono path' }, h('span', { text: e.path }),
    h('button', { class: 'btn ghost icon sm', type: 'button', 'aria-label': t('files.copy_path'), title: t('files.copy_path'),
      onclick: async () => toast((await copyText(e.path)) ? t('files.path_copied') : t('common.copy_failed'), 'ok') }, icon('copy')));
  dl.append(h('dt', { text: t('files.pv.where') }), path);
  return dl;
}

// Phone: full screen, back + name on top, the file's actions at the bottom.
export function fullPreview(e, acts) {
  const layer = h('div', { class: 'fm-full', role: 'dialog', 'aria-modal': 'true', 'aria-label': e.name });
  const close = () => { layer.classList.remove('on'); document.removeEventListener('keydown', onKey); setTimeout(() => layer.remove(), 260); document.body.style.overflow = ''; };
  const onKey = (ev) => { if (ev.key === 'Escape') close(); };
  const k = kindOf(e);
  clear(layer,
    h('div', { class: 'fm-full-top' },
      h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('common.close'), onclick: close }, icon('x')),
      h('div', { class: 'tx' }, h('p', { class: 't', text: e.name }), h('p', { class: 's', text: [k.label, e.type === 'file' ? fmtBytes(e.size) : ''].filter(Boolean).join(' · ') }))),
    h('div', { class: 'fm-full-body' + (k.preview === 'text' ? ' txt' : '') }, media(e, { big: true }),
      k.preview === 'text' || k.preview === 'image' || k.preview === 'video' ? null : details(e)),
    h('div', { class: 'fm-full-acts' }, acts.map((a) => h('button', { class: 'btn ' + (a.cls || 'ghost'), type: 'button', disabled: a.disabled || null,
      onclick: () => { if (a.close !== false) close(); a.run(); } }, fi(a.ic), h('span', { text: a.label })))));
  document.body.append(layer);
  document.body.style.overflow = 'hidden';
  document.addEventListener('keydown', onKey);
  requestAnimationFrame(() => requestAnimationFrame(() => layer.classList.add('on')));
  return close;
}


