import { h, icon, $ } from './dom.js';
import { t } from '../i18n.js';

const MAX = 3;

export function toast(text, kind = '', ms = 3200) {
  const box = $('#toasts');
  while (box.children.length >= MAX) box.firstChild.remove();
  const t = h('div', { class: 'toast ' + kind, role: kind === 'err' ? 'alert' : 'status' },
    icon(kind === 'err' ? 'alert' : kind === 'ok' ? 'check' : 'info'), h('span', { text }));
  box.append(t);
  requestAnimationFrame(() => requestAnimationFrame(() => t.classList.add('on')));
  const close = () => { t.classList.remove('on'); setTimeout(() => t.remove(), 260); };
  setTimeout(close, ms);
  t.addEventListener('click', close);
}

export const toastErr = (e) => { if (e && e.name !== 'AbortError' && e.code !== 'not_approved') toast((e && e.message) || t('common.something_wrong'), 'err', 4200); };
