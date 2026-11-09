// App-wide state with change listeners (health, session, live telemetry, connection).
const state = { health: null, session: null, live: null, conn: 'connecting', shellui: true, locked: false };
const subs = new Map();

export const store = {
  get: (k) => state[k],
  set(k, v) {
    if (state[k] === v && typeof v !== 'object') return;
    state[k] = v;
    for (const fn of subs.get(k) || []) fn(v);
  },
  on(k, fn) {
    if (!subs.has(k)) subs.set(k, new Set());
    subs.get(k).add(fn);
    return () => subs.get(k).delete(fn);
  },
};
