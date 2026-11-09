// "Approve on your PS5": shown before any protected action; the console shows Allow/Deny on the TV
// and this device may then control it for a while.
import { h, icon } from './dom.js';
import { screenArt, steps, helpNote } from './kit.js';
import { openSheet } from './sheet.js';
import { post, get } from '../api.js';
import { on } from '../sse.js';
import { store } from '../store.js';
import { toast } from './toast.js';
import { t } from '../i18n.js';

let pending = null;

function rememberDevice() {
  post('/device')
    .then(() => get('/session'))
    .then((s) => store.set('session', s))
    .catch((e) => { if (e && e.message) toast(e.message, 'err', 4200); });
}

export function requestApproval(reason) {
  if (!pending) pending = run(reason).finally(() => { pending = null; });
  return pending;
}

async function run(reason, retried) {
  let start;
  try {
    start = await post('/console/identity/approval');
  } catch (e) {
    if (e.code === 'no_session' && !retried) {
      try { await post('/session', {}); return run(reason, true); } catch (e2) { toast(e2.message, 'err', 4200); return false; }
    }
    // approval_busy: a dialog is already up (maybe ours); wait for its answer.
    if (e.code !== 'approval_busy') { toast(e.message, 'err', 4200); return false; }
    start = { expires_in: 60 };
  }
  if (start && start.state === 'allowed') { rememberDevice(); return true; }

  const total = Math.max(5, Number(start && start.expires_in) || 60);
  let left = total;
  const pulse = h('div', { class: 'pulse' }, screenArt());
  const title = h('h2', { class: 't', text: t('approve.check') });
  const msg = h('p', { class: 's', 'aria-live': 'polite', text: t('approve.asking') });
  const bar = h('i');
  const secs = h('span');
  const cd = h('div', { class: 'cd', 'aria-hidden': 'true' }, h('div', { class: 'prog' }, bar), secs);
  const how = steps([
    { ic: 'house', t: t('approve.step.home'), s: t('approve.step.home.sub') },
    { ic: 'pointer', t: t('approve.step.allow'), s: t('approve.allowed.text') },
  ]);
  const body = h('div', { class: 'appr' },
    h('div', { class: 'herocard' }, h('div', { class: 'art' }, pulse), title, msg, cd),
    how, reason ? helpNote(reason) : null);
  const paint = () => {
    secs.textContent = t('units.s', { n: left });
    bar.style.transform = `scaleX(${left / total})`;
  };
  paint(); // before it is shown, so the bar starts full instead of growing

  return openSheet({
    title: t('approve.title'), body, dismiss: false,
    actions: [{ label: t('common.cancel'), cls: 'outline', value: false }],
    onOpen: (close, sheet) => {
      let over = false;
      const finish = (ok, text) => {
        if (over) return;
        over = true;
        cleanup();
        pulse.classList.add('done');
        pulse.append(h('span', { class: 'mark' + (ok ? '' : ' no') }, icon(ok ? 'check' : 'x')));
        title.textContent = ok ? t('approve.allowed') : t('approve.not_allowed');
        msg.textContent = text;
        how.hidden = true;
        cd.hidden = true;
        if (ok) rememberDevice();
        setTimeout(() => close(ok), ok ? 900 : 1800);
      };
      const tick = setInterval(() => {
        left--;
        paint();
        if (left <= 0) finish(false, t('approve.timeout'));
      }, 1000);
      paint();
      const off = on('approval', (d) => {
        if (start.request_id && d.request_id && d.request_id !== start.request_id) return;
        if (d.state === 'allowed') finish(true, t('approve.allowed.text'));
        else if (d.state === 'denied') finish(false, t('approve.denied'));
        else if (d.state === 'unavailable') finish(false, t('approve.unavailable'));
        else finish(false, t('approve.timeout'));
      });
      // Fallback when SSE is down: the session tells us when we were approved.
      const poll = setInterval(async () => {
        try { const s = await get('/session'); store.set('session', s); if (s && s.approved) finish(true, t('approve.allowed.console')); } catch { /* keep waiting */ }
      }, 2500);
      function cleanup() { clearInterval(tick); clearInterval(poll); off(); }
      const obs = new MutationObserver(() => { if (!sheet.isConnected) { cleanup(); obs.disconnect(); } });
      obs.observe(sheet.parentNode, { childList: true });
    },
  });
}

// Runs fn; on 403 approval_required asks the TV once and retries.
export async function withApproval(fn, reason) {
  try {
    return await fn();
  } catch (e) {
    if (e.code !== 'approval_required') throw e;
    const ok = await requestApproval(reason || t('approve.reason.default'));
    if (!ok) { const x = new Error(t('errors.not_approved')); x.code = 'not_approved'; throw x; }
    return fn();
  }
}
