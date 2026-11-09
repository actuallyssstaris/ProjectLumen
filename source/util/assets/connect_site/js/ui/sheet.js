// Bottom sheet on phones, centred dialog on wide screens. Every helper returns a Promise.
import { h, icon, $, clear } from './dom.js';
import { t } from '../i18n.js';

let depth = 0;

// opts: {title, text, body: Node, actions: [{label, cls, value, icon}], dismiss: value on close}
export function openSheet(opts) {
  return new Promise((resolve) => {
    const layer = $('#layer');
    const prevFocus = document.activeElement;
    const scrim = h('div', { class: 'scrim' });
    const sheet = h('div', { class: 'sheet', role: 'dialog', 'aria-modal': 'true', 'aria-label': opts.title || t('common.dialog') });
    let done = false;
    const close = (v) => {
      if (done) return;
      done = true;
      depth--;
      scrim.classList.remove('on');
      sheet.classList.remove('on');
      document.removeEventListener('keydown', onKey);
      setTimeout(() => { scrim.remove(); sheet.remove(); }, 320);
      if (!depth) document.body.style.overflow = '';
      if (prevFocus && prevFocus.focus) prevFocus.focus({ preventScroll: true });
      resolve(v);
    };
    const onKey = (e) => { if (e.key === 'Escape') close(opts.dismiss); };
    const foot = (opts.actions || []).map((a) =>
      h('button', { class: 'btn ' + (a.cls || 'outline'), type: 'button', onclick: () => (a.onclick ? a.onclick(close) : close(a.value)) },
        a.icon ? icon(a.icon) : null, a.label));
    clear(sheet,
      h('div', { class: 'grab' }),
      h('div', { class: 'sh' },
        h('div', { class: 'tx' }, h('h2', { text: opts.title }), opts.text ? h('p', { text: opts.text }) : null),
        h('button', { class: 'btn ghost icon', type: 'button', 'aria-label': t('common.close'), onclick: () => close(opts.dismiss) }, icon('x'))),
      opts.body ? h('div', { class: 'sb' }, opts.body) : null,
      foot.length ? h('div', { class: 'sf' }, foot) : null);
    scrim.addEventListener('click', () => close(opts.dismiss));
    document.addEventListener('keydown', onKey);
    layer.append(scrim, sheet);
    depth++;
    document.body.style.overflow = 'hidden';
    requestAnimationFrame(() => requestAnimationFrame(() => {
      scrim.classList.add('on');
      sheet.classList.add('on');
      const f = sheet.querySelector('[autofocus]') || (foot.length ? foot[0] : null);
      if (f) f.focus({ preventScroll: true });
    }));
    if (opts.onOpen) opts.onOpen(close, sheet);
  });
}

export function confirmSheet({ title, text, ok = t('common.continue'), cancel = t('common.cancel'), danger = false, body }) {
  return openSheet({
    title, text, body, dismiss: false,
    actions: [
      { label: ok, cls: danger ? 'danger' : 'primary', value: true },
      { label: cancel, cls: 'outline', value: false },
    ],
  });
}

// options: [{label, value, sub}] -> chosen value or undefined
export function chooseSheet({ title, text, options, value }) {
  const list = h('div', { class: 'list opts', role: 'radiogroup' });
  let closeFn;
  for (const o of options) {
    const sel = String(o.value) === String(value);
    list.append(h('button', { class: 'row tap', type: 'button', role: 'radio', 'aria-checked': String(sel), onclick: () => closeFn(o.value), autofocus: sel || null },
      h('span', { class: 'tx' }, h('span', { class: 't', text: o.label }), o.sub ? h('span', { class: 's', text: o.sub }) : null),
      icon('check', 'i chk')));
  }
  return openSheet({ title, text, body: list, onOpen: (c) => { closeFn = c; } });
}

// Text entry. opts: {title, text, value, numeric, min, max, placeholder, validate(v)->error|''}
export function promptSheet(o) {
  const input = h('input', {
    class: 'field', type: o.numeric ? 'text' : 'text', inputmode: o.numeric ? 'numeric' : null, pattern: o.numeric ? '[0-9]*' : null,
    maxlength: o.max || null, placeholder: o.placeholder || '', autocomplete: 'off', autocapitalize: 'off', spellcheck: 'false', autofocus: true,
  });
  input.value = o.value || '';
  const hint = h('p', { class: 'hint', text: o.hint || '' });
  const check = () => {
    const v = input.value;
    let err = '';
    if (o.min && v.length < o.min) err = t('sheet.prompt.min', { n: o.min });
    if (!err && o.numeric && v && !/^\d+$/.test(v)) err = t('sheet.prompt.digits');
    if (!err && o.validate) err = o.validate(v) || '';
    hint.textContent = err || o.hint || '';
    hint.classList.toggle('err', !!err);
    input.classList.toggle('bad', !!err);
    return !err;
  };
  const form = h('form', { onsubmit: (e) => { e.preventDefault(); } }, input, hint);
  return openSheet({
    title: o.title, text: o.text, body: form,
    actions: [
      { label: o.ok || t('common.save'), cls: 'primary', onclick: (close) => { if (check()) close(input.value); } },
      { label: t('common.cancel'), cls: 'outline', value: undefined },
    ],
    onOpen: (close) => {
      form.onsubmit = (e) => { e.preventDefault(); if (check()) close(input.value); };
      input.addEventListener('input', () => { if (input.classList.contains('bad')) check(); });
    },
  });
}

// List of actions; returns the chosen value.
export function actionSheet({ title, text, items }) {
  const list = h('div', { class: 'list' });
  let closeFn;
  for (const it of items) {
    if (!it) continue;
    list.append(h('button', { class: 'row tap' + (it.danger ? ' danger' : ''), type: 'button', disabled: it.disabled || null, onclick: () => closeFn(it.value) },
      h('span', { class: 'ic' }, icon(it.icon || 'chev')),
      h('span', { class: 'tx' }, h('span', { class: 't', text: it.label }), it.sub ? h('span', { class: 's', text: it.sub }) : null),
      it.end || null));
  }
  return openSheet({ title, text, body: list, onOpen: (c) => { closeFn = c; } });
}
