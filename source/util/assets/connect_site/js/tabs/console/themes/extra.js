// Themes: Log (#/console/themes/log and the editor's Tools > Log): the credit line, then the [THEMES] lines of ShellUI's log.
// (Favourites moved to the layout manager, themes contract r2 7.1.)
import { h, icon, clear, errorState } from '../../../ui/dom.js';
import { pageHead } from '../../../ui/kit.js';
import { toast } from '../../../ui/toast.js';
import { t } from '../../../i18n.js';
import { creditBar, crumb, toList } from './common.js';

// The log with the credit line first (GPL 7(b)); also the editor's Tools > Log.
export function logBody() {
  const out = h('pre', { class: 'log zt-log', 'aria-live': 'polite' });
  const load = async (manual) => {
    try {
      const r = await fetch('/api/v1/themes/log', { credentials: 'same-origin', cache: 'no-store' });
      if (!r.ok) throw Object.assign(new Error(t('errors.state.load_failed')), { code: String(r.status) });
      const text = await r.text();
      const nl = text.indexOf('\n');
      clear(out, h('b', { class: 'zt-logcredit', text: nl < 0 ? text : text.slice(0, nl) }), '\n',
        nl < 0 || !text.slice(nl + 1).trim() ? h('span', { class: 'muted', text: t('themes.log.empty') }) : text.slice(nl + 1));
      out.scrollTop = out.scrollHeight;
      if (manual) toast(t('common.list_refreshed'), 'ok');
    } catch (e) { clear(out, errorState(e, () => load())); }
  };
  load();
  return h('div', { class: 'zt-logbox' }, h('div', { class: 'zt-logbar' }, h('button', { class: 'btn outline sm', type: 'button', onclick: () => load(true) }, icon('refresh'), t('common.refresh'))), out);
}

export function logView() {
  return h('div', null, crumb(t('themes.title'), toList), creditBar(), pageHead({ title: t('themes.log'), sub: t('themes.log.sub') }), logBody());
}
