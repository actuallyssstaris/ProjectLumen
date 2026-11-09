// Glyph picker: a sheet with every PS5 glyph this page can draw from the console (ps5icons.js), search by code.
// pickGlyph({value}) -> Promise<"F881" | null>; any typed private-use code can be used even when it is not drawn here.
import { h, clear } from './dom.js';
import { openSheet } from './sheet.js';
import { glyph, glyphCodes, loadFont, normCode } from './ps5icons.js';
import { t } from '../i18n.js';

export function pickGlyph({ value } = {}) {
  const current = normCode(value);
  const search = h('input', { class: 'field', type: 'search', placeholder: t('glyph.search'), 'aria-label': t('glyph.search.aria'),
    autocomplete: 'off', autocapitalize: 'characters', spellcheck: 'false', maxlength: 8 });
  const grid = h('div', { class: 'gpick', role: 'listbox', 'aria-label': t('glyph.grid') });
  const note = h('p', { class: 'hint' });
  let all = [], closeFn = () => {};

  const paint = () => {
    const q = search.value.trim().replace(/^(u\+|0x|\\u)/i, '').toUpperCase();
    const shown = all.filter((c) => c.includes(q));
    const typed = normCode(search.value);
    const cells = shown.map((c) => h('button', { class: 'gcell', type: 'button', role: 'option', 'aria-selected': String(c === current),
      'aria-label': t('glyph.one', { code: c }), title: 'U+' + c, onclick: () => closeFn(c) }, glyph(c), h('span', { class: 'gc', text: c })));
    if (typed && !all.includes(typed)) cells.unshift(h('button', { class: 'gcell', type: 'button', role: 'option', 'aria-selected': String(typed === current),
      'aria-label': t('glyph.use', { code: typed }), title: t('glyph.use.tip'), onclick: () => closeFn(typed) }, glyph(typed), h('span', { class: 'gc', text: t('glyph.use', { code: typed }) })));
    clear(grid, cells.length ? cells : h('p', { class: 'muted gnone', text: q ? t('glyph.none.match', { q: search.value.trim() }) : t('glyph.none') }));
  };
  search.addEventListener('input', paint);
  search.addEventListener('keydown', (e) => {
    const typed = normCode(search.value);
    if (e.key === 'Enter' && typed) { e.preventDefault(); closeFn(typed); }
  });

  clear(grid, Array.from({ length: 24 }, () => h('span', { class: 'gcell sk' })));
  Promise.all([glyphCodes(), loadFont()]).then(([codes, font]) => {
    all = codes;
    note.textContent = font ? t('glyph.count', { n: codes.length }) : t('glyph.no_font');
    paint();
    const sel = grid.querySelector('[aria-selected="true"]');
    if (sel) sel.scrollIntoView({ block: 'nearest' });
  });

  return openSheet({
    title: t('glyph.title'), text: current ? t('glyph.now', { code: 'U+' + current }) : t('glyph.text'),
    body: h('div', { class: 'gpicker' }, h('div', { class: 'gtop' }, search, note), grid), dismiss: null,
    onOpen: (close) => { closeFn = close; },
  });
}

// Own look (css/* belongs to the site's theme owner).
document.head.append(h('style', { text: `
.gpicker .gtop{position:sticky;top:-.75rem;z-index:1;margin-top:-.75rem;padding-top:.75rem;background:var(--popover)}
.gpicker .field{height:2.75rem;border-radius:9999px;font-size:.9375rem}
.gpicker .hint{margin:.5rem 2px .625rem}
.gpick{display:grid;grid-template-columns:repeat(auto-fill,minmax(4rem,1fr));gap:.5rem;padding-bottom:.25rem}
.gcell{display:flex;flex-direction:column;align-items:center;justify-content:center;gap:.25rem;height:4.5rem;border:1px solid var(--border);border-radius:var(--radius);
  background:var(--surface);color:var(--fg);cursor:pointer;transition:background .15s var(--ease),border-color .15s var(--ease)}
.gcell:hover{background:var(--hover)}
.gcell:focus-visible{outline:2px solid var(--ring);outline-offset:2px}
.gcell[aria-selected="true"]{border-color:var(--fg);background:var(--tonal)}
.gcell .p5g{font-size:1.75rem}
.gcell .gc{font:600 .6875rem/1 var(--mono);color:var(--muted-fg)}
.gcell.sk{background:var(--muted);border-color:transparent;cursor:default}
.gnone{grid-column:1/-1;padding:.75rem 2px}` }));
