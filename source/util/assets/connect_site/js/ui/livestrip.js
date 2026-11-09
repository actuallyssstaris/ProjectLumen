// Header strip under "ANIKETOS": the key live readings on every tab, fed by the SSE `telemetry` event (store 'live').
import { h } from './dom.js';
import { t, fmtBytes, fmtPct } from '../i18n.js';
import { lineIcon } from './icons.js';
import { store } from '../store.js';

const ITEMS = [['cpu', 'temp'], ['gpu', 'chip'], ['fan', 'fan'], ['ram', 'ram'], ['disk', 'disk'], ['up', 'clock']]; // live.<key>: the label

const deg = (v) => (v == null ? '–' : Math.round(v) + '°');
const pct = (v) => (v == null ? '–' : fmtPct(Math.round(v) / 100));

// 5h 06m / 2d 5h / 12m: short enough for a 320 px phone.
export function shortUptime(s) {
  if (s == null) return '–';
  const d = Math.floor(s / 86400), hh = Math.floor(s / 3600) % 24, m = Math.floor(s / 60) % 60;
  if (d) return t('live.uptime.dh', { d, h: hh });
  if (hh) return t('live.uptime.hm', { h: hh, m: String(m).padStart(2, '0') });
  return t('live.uptime.m', { m });
}

function values(l) {
  const mem = l.memory_total_mb ? l.memory_used_mb / l.memory_total_mb : null;
  const used = l.storage_total_bytes ? 1 - l.storage_free_bytes / l.storage_total_bytes : null;
  return {
    cpu: [deg(l.cpu_temperature_c)], // °C; the C is dropped to fit 320 px
    gpu: [deg(l.soc_temperature_c)],
    fan: [pct(l.fan_percent)],
    ram: [mem == null ? '–' : fmtPct(mem), mem > 0.9],
    disk: [l.storage_total_bytes ? fmtBytes(l.storage_free_bytes) : '–', used > 0.92],
    up: [shortUptime(l.uptime_seconds)],
  };
}

export function mountLiveStrip(el) {
  const vals = {};
  el.replaceChildren(...ITEMS.map(([key, ic]) => {
    const label = t('live.' + key);
    vals[key] = h('b', { text: '–' });
    return h('span', { class: 'hs', title: label }, lineIcon(ic), h('span', { class: 'sr', text: label + ' ' }), vals[key]);
  }));
  const paint = (l) => {
    if (!l) return;
    for (const [key, [text, hot]] of Object.entries(values(l))) {
      vals[key].textContent = text;
      vals[key].parentNode.classList.toggle('hot', !!hot);
    }
  };
  const stale = () => el.classList.toggle('stale', !store.get('live') || !store.get('shellui'));
  store.on('live', (l) => { paint(l); stale(); });
  store.on('shellui', stale);
  paint(store.get('live'));
  stale();
}
