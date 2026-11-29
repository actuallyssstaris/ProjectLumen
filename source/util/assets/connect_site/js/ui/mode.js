// On the PS5's own browser the page starts simple: only what the Toolbox does not already do.
const read = (store, key) => { try { return window[store].getItem(key); } catch { return null; } };

export const onPs5 = read('sessionStorage', 'ak.ps5') === '1' || /PlayStation 5/.test(navigator.userAgent);
export const fullView = read('localStorage', 'ak.full') === '1';
export const simple = onPs5 && !fullView;

export function setFullView(on) {
  try { if (on) localStorage.setItem('ak.full', '1'); else localStorage.removeItem('ak.full'); } catch { /* per browser only */ }
  location.reload();
}
