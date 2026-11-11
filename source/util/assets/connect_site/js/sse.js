// Live updates from /api/v1/events. EventSource reconnects by itself; after every
// (re)connect we emit 'resync' so open views refetch what they show.
import { store } from './store.js';
import { get } from './api.js';

const EVENTS = ['ready', 'telemetry', 'changed', 'task', 'update', 'launcher', 'cheats', 'approval', 'shellui', 'sent', 'app', 'install', 'trophies', 'saves', 'look', 'account', 'consoles', 'files', 'resync'];
const subs = new Map();
let es = null, wasOpen = false, retryTimer = 0;

export function on(ev, fn) {
  if (!subs.has(ev)) subs.set(ev, new Set());
  subs.get(ev).add(fn);
  return () => subs.get(ev).delete(fn);
}

function emit(ev, data) { for (const fn of subs.get(ev) || []) fn(data); }

export function connect() {
  if (es) es.close();
  es = new EventSource('/api/v1/events', { withCredentials: true });
  es.onopen = () => {
    store.set('conn', 'online');
    if (wasOpen) emit('resync', {});
    wasOpen = true;
  };
  es.onerror = () => {
    store.set('conn', 'reconnecting');
    if (es.readyState === EventSource.CLOSED) {
      // Closed for good (401 or server gone): check the session, then retry slowly.
      clearTimeout(retryTimer);
      retryTimer = setTimeout(async () => {
        try { await get('/session'); connect(); } catch (e) { if (e.status !== 401) { store.set('conn', 'offline'); retryTimer = setTimeout(connect, 4000); } }
      }, 1500);
    }
  };
  for (const ev of EVENTS) {
    es.addEventListener(ev, (m) => {
      let d = {};
      try { d = m.data ? JSON.parse(m.data) : {}; } catch { return; }
      if (ev === 'telemetry') store.set('live', d);
      emit(ev, d);
      if (ev === 'shellui') {
        const was = store.get('shellui');
        store.set('shellui', !!d.online);
        if (d.online && !was) emit('resync', {}); // console menu is back: refetch what is shown
      }
    });
  }
}

export function disconnect() { if (es) es.close(); es = null; wasOpen = false; }
