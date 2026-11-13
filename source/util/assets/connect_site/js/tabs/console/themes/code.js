// Themes editor, Tools > Code (themes contract r2 7.8): the theme file as the console writes it (GET /themes/{name}/file),
// read only with copy and download; "Edit" makes it editable and Save sends it back as an import over this theme
// (POST /themes/import?name=<name>, X-Replace: 1; personal values stay), then the editor reads the theme again and shows the
// import report (taken / unsafe / clamped / unknown).
import { h, icon, clear, copyText, errorState } from '../../../ui/dom.js';
import { helpNote } from '../../../ui/kit.js';
import { confirmSheet } from '../../../ui/sheet.js';
import { toast, toastErr } from '../../../ui/toast.js';
import { t } from '../../../i18n.js';
import { enc } from '../../../api.js';
import { sendFile } from './common.js';
import { ed, discardAll, loadTheme, themeChanged, notify } from './state.js';

export function codePage(name) {
  const box = h('div', { class: 'zt-code' });
  const area = h('textarea', { class: 'zt-codeta mono', readonly: true, spellcheck: 'false', autocapitalize: 'off', autocomplete: 'off', 'aria-label': t('themes.code.title') });
  const report = h('div');
  let text = '', editing = false;
  const acts = h('div', { class: 'zt-tools' });
  const paintActs = () => clear(acts,
    editing ? null : h('button', { class: 'btn outline sm', type: 'button', onclick: async () => toast((await copyText(area.value)) ? t('themes.code.copied') : t('common.copy_failed'), 'ok') }, icon('copy'), t('common.copy')),
    editing ? null : h('a', { class: 'btn outline sm', href: '/api/v1/themes/' + enc(name) + '/file', download: name + '.ztheme' }, icon('download'), t('common.download')),
    editing ? null : h('button', { class: 'btn tonal sm', type: 'button', onclick: () => { editing = true; area.readOnly = false; area.focus(); paintActs(); } }, icon('brush'), t('themes.code.edit')),
    editing ? h('button', { class: 'btn ghost sm', type: 'button', onclick: () => { editing = false; area.readOnly = true; area.value = text; paintActs(); } }, t('common.cancel')) : null,
    editing ? h('button', { class: 'btn primary sm', type: 'button', onclick: save }, icon('save'), t('common.save')) : null);
  async function save() {
    if (ed.pending.size && !(await confirmSheet({ title: t('themes.code.save'), text: t('themes.code.unsaved'), ok: t('common.save'), danger: true }))) return;
    const file = new File([area.value], name + '.ztheme', { type: 'text/plain' });
    try {
      const r = await sendFile('POST', '/themes/import?name=' + enc(name), file, { 'X-Replace': '1' }, null);
      const rep = r.report || {};
      clear(report, helpNote(t('themes.code.report', { taken: rep.taken || 0, unsafe: rep.unsafe || 0, clamped: rep.clamped || 0, unknown: rep.unknown || 0 })));
      toast(t('themes.code.saved'), 'ok');
      editing = false;
      area.readOnly = true;
      themeChanged(name);
      discardAll();
      await loadTheme(name);
      notify();
      load();
    } catch (e) { toastErr(e); }
  }
  async function load() {
    try {
      const r = await fetch('/api/v1/themes/' + enc(name) + '/file', { credentials: 'same-origin', cache: 'no-store' });
      if (!r.ok) throw Object.assign(new Error(t('errors.state.load_failed')), { code: String(r.status) });
      text = await r.text();
      if (!editing) area.value = text;
    } catch (e) { clear(box, errorState(e, () => location.reload())); }
  }
  paintActs();
  load();
  return clear(box, helpNote(t('themes.code.help')), acts, report, area);
}
