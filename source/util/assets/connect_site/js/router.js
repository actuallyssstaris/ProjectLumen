// Hash routes: #/<tab>/<rest...>. Each tab owns everything after its name.
const subs = new Set();
let last = null;
let fired = null;

const decode = (part) => { try { return decodeURIComponent(part); } catch { return part; } };

export function current() {
  const raw = location.hash.replace(/^#\/?/, '');
  const [tab, ...rest] = raw.split('/').map(decode);
  return { tab: tab || 'console', rest: rest.filter(Boolean) };
}

function hashFor(tab, rest) {
  return '#/' + [tab, ...rest].map(encodeURIComponent).join('/');
}

export function go(tab, ...rest) {
  const hash = hashFor(tab, rest);
  if (location.hash === hash) return;
  history.pushState(null, '', hash);
  fire();
}

// Back inside a tab: pop one level, or go to the tab root.
export function up() {
  const r = current();
  go(r.tab, ...r.rest.slice(0, -1));
}

export function onRoute(fn) { subs.add(fn); }

function fire() {
  const hash = location.hash;
  if (hash === fired) return;
  fired = hash;
  const r = current();
  const depth = r.rest.length;
  const dir = last && last.tab === r.tab ? (depth < last.rest.length ? 'back' : 'fwd') : 'tab';
  last = r;
  for (const fn of subs) fn(r, dir);
}

window.addEventListener('popstate', fire);
window.addEventListener('hashchange', fire);

export function start() {
  let pending = '';
  try {
    pending = sessionStorage.getItem('ak.pending') || '';
    sessionStorage.removeItem('ak.pending');
  } catch {}
  if (pending) history.replaceState(null, '', pending);
  else if (!location.hash) history.replaceState(null, '', hashFor('console', []));
  fired = null;
  fire();
  window.__akReady = true;
}
