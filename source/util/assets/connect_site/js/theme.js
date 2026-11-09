// Light/dark theme: follows the system unless the viewer picked one (stored per browser).
const KEY = 'theme';
const light = matchMedia('(prefers-color-scheme: light)');
let picked = null; // used when storage is blocked

export function getTheme() {
  let t = picked;
  try { t = localStorage.getItem(KEY); } catch { /* blocked */ }
  return t === 'light' || t === 'dark' ? t : 'system';
}

function apply() {
  const t = getTheme();
  const mode = t === 'system' ? (light.matches ? 'light' : 'dark') : t;
  document.documentElement.dataset.theme = mode;
  const meta = document.querySelector('meta[name=theme-color]');
  if (meta) meta.content = mode === 'light' ? '#f3f3f6' : '#0b0b0c';
}

export function setTheme(t) {
  picked = t;
  try { if (t === 'light' || t === 'dark') localStorage.setItem(KEY, t); else localStorage.removeItem(KEY); } catch { /* private mode: this visit only */ }
  apply();
}

light.addEventListener('change', apply);
apply();
