// Themes layout manager: drag and drop with Pointer Events (mouse, pen and touch). A mouse drags a whole item; touch and pen
// drag by the item's grip (so lists still scroll on phones). A copy of the item follows the pointer; the drop target under
// it lights up. Every list using this also has a tap fallback (tap an item, then tap where it goes) and up/down buttons.
import { h } from '../../../ui/dom.js';

const targets = new WeakMap(); // element -> {accept(payload), drop(payload)}
let picked = null;             // tap fallback: {payload, el, label}
const listeners = new Set();

export function dropTarget(el, drop, accept = () => true) {
  targets.set(el, { drop, accept });
  el.classList.add('zt-drop');
  el.addEventListener('click', (ev) => {
    if (!picked || picked.el === el || ev.target.closest('.zt-drop') !== el || ev.target.closest('button,input,a')) return;
    if (!accept(picked.payload)) return;
    ev.stopPropagation();
    const p = picked.payload;
    unpick();
    drop(p);
  });
  return el;
}

const findTarget = (x, y, payload) => {
  let n = document.elementFromPoint(x, y);
  while (n && n !== document.body) {
    const tg = targets.get(n);
    if (tg && tg.accept(payload)) return { el: n, tg };
    n = n.parentElement;
  }
  return null;
};

// Tap fallback: the picked item (one at a time), and who wants to know (a banner).
export function pick(payload, el, label) {
  if (picked && picked.el === el) { unpick(); return; }
  unpick();
  picked = { payload, el, label };
  el.classList.add('zt-picked');
  for (const fn of listeners) fn(picked);
}
export function unpick() {
  if (!picked) return;
  picked.el.classList.remove('zt-picked');
  picked = null;
  for (const fn of listeners) fn(null);
}
export const pickedNow = () => picked;
export function onPick(fn) { listeners.add(fn); return () => listeners.delete(fn); }

export function dragSource(el, payload, label) {
  el.classList.add('zt-dsrc');
  el.addEventListener('pointerdown', (ev) => {
    if (ev.button > 0 || ev.target.closest('button:not(.zt-dg),input,a')) return;
    const byGrip = !!ev.target.closest('.zt-dg');
    if (ev.pointerType !== 'mouse' && !byGrip) return;
    const sx = ev.clientX, sy = ev.clientY;
    let ghost = null, over = null;
    const move = (m) => {
      if (!ghost) {
        if (Math.abs(m.clientX - sx) + Math.abs(m.clientY - sy) < 6) return;
        const r = el.getBoundingClientRect();
        ghost = el.cloneNode(true);
        ghost.classList.add('zt-ghost');
        Object.assign(ghost.style, { width: r.width + 'px', height: r.height + 'px' });
        document.body.append(ghost);
        el.classList.add('zt-dragging');
      }
      m.preventDefault();
      ghost.style.transform = `translate(${m.clientX - 24}px, ${m.clientY - 24}px)`;
      const hit = findTarget(m.clientX, m.clientY, payload);
      if ((hit && hit.el) !== over) { if (over) over.classList.remove('over'); over = hit && hit.el; if (over) over.classList.add('over'); }
    };
    const up = (u) => {
      window.removeEventListener('pointermove', move);
      window.removeEventListener('pointerup', up);
      window.removeEventListener('pointercancel', up);
      if (over) over.classList.remove('over');
      if (!ghost) return;
      ghost.remove();
      el.classList.remove('zt-dragging');
      if (u.type === 'pointercancel') return;
      const hit = findTarget(u.clientX, u.clientY, payload);
      // a drag ends with a click on the item: swallow it so the tap fallback does not pick it
      el.addEventListener('click', (c) => c.stopPropagation(), { capture: true, once: true });
      if (hit) hit.tg.drop(payload);
    };
    window.addEventListener('pointermove', move, { passive: false });
    window.addEventListener('pointerup', up);
    window.addEventListener('pointercancel', up);
  });
  el.addEventListener('click', (ev) => {
    if (ev.target.closest('button:not(.zt-dg),input,a')) return;
    if (picked && picked.el !== el && targets.has(el) && targets.get(el).accept(picked.payload)) return; // dropping onto this item
    ev.stopPropagation();
    pick(payload, el, label);
  });
  return el;
}

// The grip touch and pen drag by.
export const grip = (label) => h('span', { class: 'zt-dg', 'aria-hidden': 'true', title: label || '' });
