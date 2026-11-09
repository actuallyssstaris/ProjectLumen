// Full-screen PIN lock (PIN set in Toolbox > Connect).
import { h, icon } from './dom.js';
import { post } from '../api.js';
import { t } from '../i18n.js';

export function showLock(onUnlocked) {
  if (document.getElementById('lock')) return;
  const field = h('input', { class: 'field pin', id: 'pin', type: 'password', inputmode: 'numeric', pattern: '[0-9]*', minlength: '4', maxlength: '8',
    autocomplete: 'current-password', 'aria-label': t('pin.field'), required: true });
  const btn = h('button', { class: 'btn primary lg', type: 'submit' }, icon('unlock'), t('pin.unlock'));
  const msg = h('p', { class: 'hint', 'aria-live': 'polite' });
  let until = 0;
  const say = (t, err) => { msg.textContent = t; msg.classList.toggle('err', !!err); };
  const countdown = () => {
    const left = Math.ceil((until - Date.now()) / 1000);
    if (left > 0) { say(t('pin.wait', { n: left }), true); btn.disabled = true; setTimeout(countdown, 500); }
    else { until = 0; btn.disabled = false; say(''); }
  };
  const form = h('form', { autocomplete: 'off', onsubmit: async (e) => {
    e.preventDefault();
    const pin = field.value.replace(/\D/g, '');
    if (pin.length < 4) { say(t('pin.length'), true); return; }
    btn.disabled = true;
    try {
      await post('/session', { pin });
      lock.remove();
      onUnlocked();
    } catch (err) {
      btn.disabled = false;
      field.value = '';
      field.classList.remove('shake');
      void field.offsetWidth; // restart the shake
      field.classList.add('shake', 'bad');
      if (err.status === 429) { until = Date.now() + (err.retryAfter || 30) * 1000; countdown(); }
      else say(err.status === 401 ? t('errors.wrong_pin') : err.message, true);
    }
  } }, field, btn);
  const lock = h('div', { id: 'lock', role: 'dialog', 'aria-modal': 'true', 'aria-labelledby': 'locktitle' },
    h('div', { class: 'lockbox' },
      h('h1', { id: 'locktitle', text: 'Aniketos' }),
      h('p', { class: 'muted', text: t('pin.text') }),
      form, msg));
  document.body.append(lock);
  setTimeout(() => field.focus(), 60);
}
