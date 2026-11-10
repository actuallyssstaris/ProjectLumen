// Desktop right-click menu: items {label, ic, kbd, run, disabled, danger} or '-' for a line. Arrow keys move, Esc closes.
import { h } from '../../ui/dom.js';
import { fi } from './kinds.js';

let open = null;

export function closeMenu() {
  if (!open) return;
  open.remove();
  open = null;
  document.removeEventListener('pointerdown', outside, true);
  document.removeEventListener('keydown', keys, true);
  window.removeEventListener('blur', closeMenu);
  window.removeEventListener('resize', closeMenu);
}

function outside(e) { if (open && !open.contains(e.target)) closeMenu(); }

function keys(e) {
  const btns = [...open.querySelectorAll('button:not(:disabled)')];
  const i = btns.indexOf(document.activeElement);
  if (e.key === 'Escape') { e.preventDefault(); e.stopPropagation(); closeMenu(); }
  else if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
    e.preventDefault(); e.stopPropagation();
    btns[(i + (e.key === 'ArrowDown' ? 1 : btns.length - 1)) % btns.length]?.focus();
  }
}

export function openMenu(x, y, items) {
  closeMenu();
  open = h('div', { class: 'fm-menu', role: 'menu' }, items.filter(Boolean).map((it) => (it === '-' ? h('hr')
    : h('button', { type: 'button', role: 'menuitem', class: it.danger ? 'danger' : null, disabled: it.disabled || null,
      onclick: () => { closeMenu(); it.run(); } }, fi(it.ic), h('span', { class: 't', text: it.label }), it.kbd ? h('kbd', { text: it.kbd }) : null))));
  document.body.append(open);
  const r = open.getBoundingClientRect();
  const left = Math.min(x, innerWidth - r.width - 8), top = Math.min(y, innerHeight - r.height - 8);
  open.style.left = Math.max(8, left) + 'px';
  open.style.top = Math.max(8, top) + 'px';
  document.addEventListener('pointerdown', outside, true);
  document.addEventListener('keydown', keys, true);
  window.addEventListener('blur', closeMenu);
  window.addEventListener('resize', closeMenu);
  open.querySelector('button:not(:disabled)')?.focus({ preventScroll: true });
}
