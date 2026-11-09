// Autostart order: drag the handle (or press and hold a row) to reorder; arrow keys on the handle.
// The console renumbers priorities 999, 989, ... like the Toolbox does.
import { h, icon, row, empty } from '../../ui/dom.js';
import { put } from '../../api.js';
import { go } from '../../router.js';
import { toastErr } from '../../ui/toast.js';
import { chooseSheet } from '../../ui/sheet.js';
import { payloads, setAuto, pickDelay, unAuto, where } from '../payloads.js';
import { t, tn } from '../../i18n.js';

const byPriority = (a, b) => (b.priority || 0) - (a.priority || 0) || a.name.localeCompare(b.name);

async function saveOrder(ids, prev) {
  const all = payloads.items();
  const pos = new Map(ids.map((id, i) => [id, i]));
  payloads.set(all.map((p) => (pos.has(p.id) ? { ...p, priority: 999 - 10 * pos.get(p.id) } : p)));
  try {
    const d = await put('/payloads/order', { ids });
    if (d && d.items) payloads.set(d.items);
  } catch (e) {
    if (e.code === 'invalid_order') { payloads.reload(); toastErr(new Error(t('errors.invalid_order'))); return; }
    payloads.set(prev);
    toastErr(e);
  }
}

let dragging = false;
// Blocks page scrolling while a row is lifted (touch).
document.addEventListener('touchmove', (e) => { if (dragging) e.preventDefault(); }, { passive: false });

function makeDraggable(list, el, handle) {
  let startY = 0, idx = 0, to = 0, rows = [], tops = [], hgt = 0, active = false, holdTimer = 0, pid = null;

  const begin = (y) => {
    rows = [...list.children];
    idx = rows.indexOf(el);
    to = idx;
    tops = rows.map((r) => r.offsetTop);
    hgt = el.offsetHeight;
    startY = y;
    active = true;
    dragging = true;
    el.classList.add('lift');
    rows.forEach((r) => { if (r !== el) r.classList.add('shift'); });
    if (navigator.vibrate) navigator.vibrate(8);
  };
  const move = (y) => {
    const dy = Math.max(tops[0] - tops[idx], Math.min(tops[rows.length - 1] - tops[idx], y - startY));
    el.style.transform = `translateY(${dy}px)`;
    const mid = tops[idx] + dy + hgt / 2;
    to = 0;
    rows.forEach((r, i) => { if (i !== idx && tops[i] + r.offsetHeight / 2 < mid) to++; });
    rows.forEach((r, i) => {
      if (r === el) return;
      const shift = idx < to && i > idx && i <= to ? -hgt : to < idx && i >= to && i < idx ? hgt : 0;
      r.style.transform = shift ? `translateY(${shift}px)` : '';
    });
  };
  const end = () => {
    clearTimeout(holdTimer);
    if (!active) return;
    active = false;
    dragging = false;
    rows.forEach((r) => { r.style.transform = ''; r.classList.remove('shift', 'lift'); });
    if (to !== idx) {
      const prev = payloads.items();
      const ids = rows.map((r) => r.dataset.id);
      ids.splice(to, 0, ids.splice(idx, 1)[0]);
      saveOrder(ids, prev);
    }
  };

  handle.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    pid = e.pointerId;
    handle.setPointerCapture(pid);
    begin(e.clientY);
  });
  handle.addEventListener('pointermove', (e) => { if (active && e.pointerId === pid) move(e.clientY); });
  handle.addEventListener('pointerup', end);
  handle.addEventListener('pointercancel', end);

  // Press and hold anywhere on the row (touch).
  el.addEventListener('pointerdown', (e) => {
    if (e.pointerType !== 'touch' || handle.contains(e.target)) return;
    const y0 = e.clientY;
    holdTimer = setTimeout(() => { el.setPointerCapture(e.pointerId); pid = e.pointerId; begin(y0); el.dataset.held = '1'; }, 380);
    const cancel = (ev) => { if (!active && Math.abs(ev.clientY - y0) > 8) clearTimeout(holdTimer); };
    el.addEventListener('pointermove', cancel);
    el.addEventListener('pointerup', () => el.removeEventListener('pointermove', cancel), { once: true });
  });
  el.addEventListener('pointermove', (e) => { if (active && e.pointerId === pid && !handle.hasPointerCapture(pid)) move(e.clientY); });
  el.addEventListener('pointerup', end);
  el.addEventListener('pointercancel', end);
  el.addEventListener('click', (e) => { if (el.dataset.held) { e.stopImmediatePropagation(); e.preventDefault(); delete el.dataset.held; } }, true);

  handle.addEventListener('keydown', (e) => {
    if (e.key !== 'ArrowUp' && e.key !== 'ArrowDown') return;
    e.preventDefault();
    const ids = [...list.children].map((r) => r.dataset.id);
    const i = ids.indexOf(el.dataset.id), j = i + (e.key === 'ArrowUp' ? -1 : 1);
    if (j < 0 || j >= ids.length) return;
    [ids[i], ids[j]] = [ids[j], ids[i]];
    saveOrder(ids, payloads.items());
    requestAnimationFrame(() => { const again = document.querySelector(`.ord [data-id="${ids[j]}"] .handle`); if (again) again.focus(); });
  });
}

async function add(candidates) {
  const id = await chooseSheet({ title: t('auto.add.title'), text: t('auto.add.text'), options: candidates.map((p) => ({ label: p.name, value: p.id, sub: where(p) })) });
  const p = id && payloads.byId(id);
  if (p) setAuto(p, { autostart: true });
}

export function autostartView(items) {
  const on = items.filter((p) => p.autostart).sort(byPriority);
  const off = items.filter((p) => !p.autostart);
  const list = h('div', { class: 'list ord', role: 'list' });
  on.forEach((p, i) => {
    const handle = h('button', { class: 'handle', type: 'button', 'aria-label': t('auto.move', { name: p.name }) }, icon('grip'));
    const el = row({ t: p.name, s: [where(p), t('auto.delay', { n: p.delay || 0 })].join(' · '),
      attrs: { 'data-id': p.id, role: 'listitem' }, lead: [handle, h('span', { class: 'num', text: String(i + 1) })],
      end: [h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('auto.delay.for', { name: p.name }), title: t('payloads.delay'), onclick: () => pickDelay(p) }, icon('clock')),
        h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('auto.remove.aria', { name: p.name }), title: t('payloads.unauto'), onclick: () => unAuto(p) }, icon('xcircle'))] });
    list.append(el);
    makeDraggable(list, el, handle);
  });
  return [
    payloads.master() ? null : h('p', { class: 'note', style: { marginTop: 0, marginBottom: '.75rem', color: 'var(--warn)' } },
      t('auto.off') + ' ', h('a', { href: '#/toolbox/pldc_autostart.xml', style: { textDecoration: 'underline' } }, t('auto.off.link'))),
    h('p', { class: 'note', style: { marginTop: 0, marginBottom: '1rem' } }, ...tn('auto.note', { grip: icon('grip', 'i') })),
    on.length ? list : h('div', { class: 'list' }, empty('sparkles', t('auto.empty'), t('auto.empty.text'))),
    h('div', { style: { display: 'flex', flexWrap: 'wrap', gap: '.5rem', marginTop: '1rem' } },
      h('button', { class: 'btn outline', type: 'button', disabled: !off.length, onclick: () => add(off) }, icon('plusbox'), t('auto.add')),
      h('button', { class: 'btn ghost', type: 'button', onclick: () => go('toolbox', 'pldc_autostart.xml') }, icon('wrench'), t('auto.toolbox'))),
  ];
}
