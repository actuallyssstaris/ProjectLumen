// Desktop (>= 1024 px: the results table beside the sidebar needs it) controls of the Memory Debugger (memdbg.js), made of the
// Files tab's desktop parts: a field that opens the popup menu, its checkbox (.cb) with a third state, a cell edited in place.
// Phones keep the sheets.
import { h, icon } from '../../ui/dom.js';
import { actionSheet } from '../../ui/sheet.js';
import { openMenu } from '../files/menu.js';
import { toast, toastErr } from '../../ui/toast.js';

export const wide = matchMedia('(min-width:1024px)');

// The popup menu at an element (under it) or at a mouse event; resolves with the chosen item's value, never when dismissed.
// items: [{value, label, icon, danger, on, sub}]; on: a radio choice that is the current one.
export function menuAt(at, items, radio) {
  return new Promise((resolve) => {
    const list = items.filter(Boolean);
    const r = at instanceof Element ? at.getBoundingClientRect() : { left: at.clientX, bottom: at.clientY, width: 0 };
    openMenu(r.left, r.bottom + (at instanceof Element ? 4 : 0), list.map((it) => ({ label: it.label, ic: radio ? 'check' : it.icon, danger: it.danger, disabled: it.disabled, run: () => resolve(it.value) })));
    const menu = document.querySelector('body>.fm-menu');
    if (!menu) return;
    menu.classList.add('dk-menu');
    if (at instanceof Element) menu.style.minWidth = r.width + 'px';
    [...menu.querySelectorAll('button')].forEach((b, i) => {
      if (list[i].sub) b.title = list[i].sub;
      if (radio) { b.setAttribute('role', 'menuitemradio'); b.setAttribute('aria-checked', String(!!list[i].on)); }
    });
    if (radio) menu.querySelector('[aria-checked=true]')?.focus({ preventScroll: true });
  });
}

// A row's actions: the popup menu at the button on desktop, the action sheet on a phone.
export const choose = (at, o) => (wide.matches && at ? menuAt(at, o.items) : actionSheet(o));

// A labelled dropdown (a .field that opens the popup menu, as the Files tab's sort button); the same props as memdbg.js
// pick(); bare: the button alone (a table cell).
export function drop({ label, options, value, onChange, disabled, bare }) {
  const cur = () => options.find((o) => o.value === value) || options[0];
  const v = h('span', { class: 'v', text: cur().label });
  const b = h('button', { class: bare ? 'btn ghost sm dk-drop' : 'field pick', type: 'button', disabled: !!disabled, 'aria-haspopup': 'menu', 'aria-label': `${label}: ${cur().label}`, title: cur().sub || null, onclick: async () => {
    const x = await menuAt(b, options.map((o) => ({ ...o, on: o.value === value })), true);
    if (x === value) return;
    value = x;
    v.textContent = cur().label;
    b.setAttribute('aria-label', `${label}: ${cur().label}`);
    onChange(x);
  } }, v, icon('chev', 'i chev'));
  return bare ? b : h('div', { class: 'fm-fl' }, h('span', { text: label }), b);
}

// A titled group of the sidebar: the Files sidebar's section label, then its controls.
export const sec = (title, ...kids) => h('div', { class: 'dk-sec' }, h('p', { class: 'fm-sh', text: title }), ...kids);

// A box with three states, as memory scanners have it: true (ticked: only such memory), false (empty: none of it),
// undefined (dash: either). A click goes either -> only -> none -> either. hints: {true, false, mixed} tooltips.
// two: a plain box (true/false).
export function triBox({ label, value, onChange, disabled, hints, two }) {
  const st = value === true ? 'true' : value === false || two ? 'false' : 'mixed';
  const next = two ? !value : value === undefined ? true : value === true ? false : undefined;
  return h('button', { class: 'dk-cbx', type: 'button', role: 'checkbox', 'aria-checked': st, disabled: !!disabled, title: hints ? hints[st] : null, onclick: () => onChange(next) },
    h('span', { class: 'cb', 'aria-checked': st }, icon('check')), h('span', { class: 'l', text: label }));
}

// Turns a cell into a text field: Enter checks and commits (an error keeps the field open), Escape or leaving it puts the
// cell back. commit(text) may ask more and returns when it is done; done() runs after the cell is back.
export function editCell(cell, { value, validate, commit, done }) {
  if (cell.querySelector('input')) return;
  const old = [...cell.childNodes];
  const input = h('input', { class: 'field mono', type: 'text', autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false' });
  input.value = value;
  let busy = false, over = false;
  const end = () => {
    if (over) return;
    over = true;
    const back = document.activeElement === input || !document.activeElement || document.activeElement === document.body;
    cell.replaceChildren(...old);
    if (back) cell.closest('[tabindex]')?.focus({ preventScroll: true });
    if (done) done();
  };
  input.addEventListener('keydown', async (e) => {
    e.stopPropagation();
    if (e.key === 'Escape') { e.preventDefault(); end(); return; }
    if (e.key !== 'Enter' || busy) return;
    e.preventDefault();
    const err = validate ? validate(input.value) : '';
    input.classList.toggle('bad', !!err);
    if (err) { toast(err, 'err'); return; }
    busy = true;
    try { await commit(input.value); end(); } catch (x) { toastErr(x); input.focus(); } finally { busy = false; }
  });
  input.addEventListener('blur', () => { if (!busy) end(); });
  input.addEventListener('click', (e) => e.stopPropagation());
  input.addEventListener('dblclick', (e) => e.stopPropagation());
  cell.replaceChildren(input);
  input.focus();
  input.select();
}

// The table checkbox (rows and the header's select-all): the Files tab's .cb. on: true, false or 'mixed'.
export const tick = (on, label, toggle) => h('button', { class: 'cb', type: 'button', role: 'checkbox', 'aria-checked': String(on), 'aria-label': label, onclick: toggle }, icon('check'));
export const setTick = (b, on) => b.setAttribute('aria-checked', String(on));
