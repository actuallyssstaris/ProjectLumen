// Hash routes: #/<tab>/<rest...>. Each tab owns everything after its name.
const subs = new Set();
let last = null;

export function current() {
  const raw = location.hash.replace(/^#\/?/, '');
  const [tab, ...rest] = raw.split('/').map((p) => { try { return decodeURIComponent(p); } catch { return p; } });
  return { tab: tab || 'console', rest: rest.filter(Boolean) };
}

export function go(tab, ...rest) {
  const hash = '#/' + [tab, ...rest].map(encodeURIComponent).join('/');
  if (location.hash !== hash) location.hash = hash;
}

// Back inside a tab: pop one level, or go to the tab root.
export function up() {
  const r = current();
  go(r.tab, ...r.rest.slice(0, -1));
}

export function onRoute(fn) { subs.add(fn); }

function fire() {
  const r = current();
  const depth = r.rest.length;
  const dir = last && last.tab === r.tab ? (depth < last.rest.length ? 'back' : 'fwd') : 'tab';
  last = r;
  for (const fn of subs) fn(r, dir);
}

window.addEventListener('hashchange', fire);
export const start = fire;
