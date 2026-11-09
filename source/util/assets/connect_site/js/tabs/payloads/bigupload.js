// Large raw-body upload card (packages, game images): no size cap, so the free space, the name and the
// approval are checked BEFORE the first byte goes out (a refusal after gigabytes would waste minutes).
// Progress shows bytes, speed and time left; the XHR has no timeout (big files take minutes).
import { h, icon, clear } from '../../ui/dom.js';
import { t, fmtBytes, fmtPct, fmtSpan } from '../../i18n.js';
import { get, upload } from '../../api.js';
import { store } from '../../store.js';
import { toast } from '../../ui/toast.js';
import { confirmSheet } from '../../ui/sheet.js';
import { requestApproval } from '../../ui/approve.js';

// "Choose a .prx, .sprx or .elf file."
export const chooseType = (exts) => t('upload.choose_type', { types: exts.map((e) => '.' + e).join(', ').replace(/, ([^,]*)$/, ' ' + t('upload.or') + ' $1') });

const GIB = 1024 ** 3;
const ERR = {
  no_space: t('upload.err.no_space'),
  busy: t('upload.err.busy'),
  not_pkg: t('errors.not_pkg'),
  invalid_name: t('upload.err.invalid_name'),
  network: t('upload.err.network'),
};

const left = (s) => (!isFinite(s) || s <= 0 ? '' : t('time.left', { time: fmtSpan(s) }));

// Session already allowed for Dangerous routes? (a PIN, open access, or a recent TV approval)
async function allowed(reason) {
  const hl = store.get('health') || {};
  if (hl.pin || hl.trust_all) return true;
  try {
    const s = await get('/session');
    store.set('session', s);
    if (s.approved || s.trust_all) return true;
  } catch { /* ask anyway */ }
  return requestApproval(reason);
}

// o: {key, ic, title, tip(), exts:[..], accept, path, reason, check(file)->Promise<msg|''>, free()->bytes|null,
//     exists(file)->bool, done(item, file)->[buttons]}
export function bigUploadCard(o) {
  const input = h('input', { id: o.key + '-file', type: 'file', accept: o.accept, class: 'sr', onchange: () => { const f = input.files[0]; input.value = ''; if (f) start(f); } });
  const card = h('div', { class: 'upcard' });
  let xhrBusy = false;

  function idle() {
    card.removeAttribute('data-busy');
    xhrBusy = false;
    const drop = h('label', { class: 'drop', for: input.id },
      h('span', { class: 'ic' }, icon(o.ic)),
      h('span', { class: 'tx' }, h('span', { class: 't', text: o.title }), h('p', { text: o.tip() })),
      h('span', { class: 'btn primary' }, icon('file'), t('common.choose_file')));
    for (const ev of ['dragenter', 'dragover']) drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.add('over'); });
    for (const ev of ['dragleave', 'drop']) drop.addEventListener(ev, (e) => { e.preventDefault(); drop.classList.remove('over'); });
    drop.addEventListener('drop', (e) => { const f = e.dataTransfer.files[0]; if (f) start(f); });
    clear(card, drop, input);
  }

  function failed(file, msg) {
    card.removeAttribute('data-busy');
    xhrBusy = false;
    clear(card, h('div', { class: 'up' },
      h('div', { class: 'top' }, h('span', { class: 'ic' }, icon('alert')), h('div', { class: 'tx' }, h('p', { class: 't ell', text: file.name }), h('p', { class: 'hint err', style: { marginTop: '2px' }, text: msg }))),
      h('div', { class: 'acts' },
        h('button', { class: 'btn outline', type: 'button', onclick: () => input.click() }, icon('file'), t('common.choose_another')),
        h('button', { class: 'btn ghost', type: 'button', onclick: idle }, t('common.close')))), input);
  }

  function done(file, item) {
    card.removeAttribute('data-busy');
    xhrBusy = false;
    clear(card, h('div', { class: 'up' },
      h('div', { class: 'top' }, h('span', { class: 'ic' }, icon('check')), h('div', { class: 'tx' },
        h('p', { class: 't ell', text: (item && item.name) || file.name }),
        h('p', { class: 'muted', style: { fontSize: '.875rem' }, text: t(item && item.replaced ? 'upload.replaced' : 'upload.saved', { size: fmtBytes(file.size) }) }))),
      o.note ? o.note(item) : null,
      h('div', { class: 'acts' }, o.done ? o.done(item || {}, file, idle) : null, h('button', { class: 'btn ghost', type: 'button', onclick: idle }, t('common.done')))), input);
  }

  async function start(file) {
    if (xhrBusy) return;
    if (!new RegExp('\\.(' + o.exts.join('|') + ')$', 'i').test(file.name)) return failed(file, chooseType(o.exts));
    if (file.name.startsWith('.') || /[/\\:]/.test(file.name) || new TextEncoder().encode(file.name).length > 200) return failed(file, ERR.invalid_name);
    if (!file.size) return failed(file, t('upload.empty'));
    const bad = o.check ? await o.check(file) : '';
    if (bad) return failed(file, bad);
    const free = o.free();
    if (free != null && file.size + GIB > free) return failed(file, t('upload.err.needs', { need: fmtBytes(file.size + GIB), free: fmtBytes(free) }));
    let replace = false;
    if (o.exists(file)) {
      if (!(await confirmSheet({ title: t('upload.replace.title'), text: t('upload.replace.text', { name: file.name }), ok: t('common.replace'), danger: true }))) return;
      replace = true;
    }
    if (!(await allowed(o.reason))) return failed(file, t('errors.not_approved'));
    send(file, replace);
  }

  async function send(file, replace) {
    xhrBusy = true;
    card.setAttribute('data-busy', '');
    const bar = h('i');
    const pct = h('span', { class: 'mono', text: fmtPct(0) });
    const sub = h('p', { class: 'muted mono', style: { fontSize: '.8125rem' }, text: t('common.of', { done: fmtBytes(0), total: fmtBytes(file.size) }) });
    clear(card, h('div', { class: 'up' },
      h('div', { class: 'top' }, h('span', { class: 'ic' }, icon('upload')), h('div', { class: 'tx' }, h('p', { class: 't ell', text: file.name }), sub), pct),
      h('div', { class: 'prog' }, bar),
      h('div', { class: 'acts' }, h('button', { class: 'btn ghost sm', type: 'button', onclick: () => upload.current && upload.current.abort() }, icon('x'), t('common.cancel')))), input);
    const t0 = performance.now();
    let rate = 0, lastT = t0, lastB = 0;
    try {
      const item = await upload(o.path, file, replace ? { 'X-Replace': '1' } : null, (f) => {
        const now = performance.now(), b = file.size * f;
        if (now - lastT > 400) { const r = (b - lastB) / ((now - lastT) / 1000); rate = rate ? rate * 0.7 + r * 0.3 : r; lastT = now; lastB = b; }
        bar.style.transform = `scaleX(${f})`;
        pct.textContent = fmtPct(Math.floor(f * 100) / 100);
        sub.textContent = f >= 1 ? t('upload.finishing')
          : [t('common.of', { done: fmtBytes(b), total: fmtBytes(file.size) }), rate ? t('upload.rate', { rate: fmtBytes(rate) }) : '', rate ? left((file.size - b) / rate) : ''].filter(Boolean).join(' · ');
      });
      done(file, item);
      toast(t('upload.saved.toast', { name: file.name }), 'ok');
      if (o.after) o.after(item);
    } catch (e) {
      if (e.code === 'aborted') return idle();
      if (e.code === 'exists' && !replace) {
        const ok = await confirmSheet({ title: t('upload.replace.title'), text: t('upload.replace.text', { name: file.name }), ok: t('common.replace'), danger: true });
        return ok ? send(file, true) : idle();
      }
      if (e.code === 'approval_required' && (await requestApproval(o.reason))) return send(file, replace);
      failed(file, ERR[e.code] || e.message);
    }
  }

  idle();
  card.repaint = () => { if (!card.hasAttribute('data-busy') && card.querySelector('.drop')) idle(); }; // free space in the tip changed
  return card;
}
