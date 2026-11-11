// The Home page's particles (the same preset the Console tab's hero draws),
// reused behind the other tabs as a light band under the title: Files stops
// above its storage band and Logs keeps a shorter one. No separate effect:
// whatever the user set under Console > Home look appears here too.
import { h } from './dom.js';
import { get } from '../api.js';
import { on } from '../sse.js';
import { particles } from '../tabs/console/particles.js';

const reduced = matchMedia('(prefers-reduced-motion: reduce)');
const bands = new Set();
let look = null, request = null;

const loadLook = () => request || (request = get('/console/look').then((d) => (look = d)).catch(() => null));

function apply(band, l) {
  const p = l && l.particles;
  if (!p || !p.enabled) {
    band.particles = null;
    band.pt.set({ enabled: false });
    return;
  }
  band.particles = p;
  band.pt.set(p);
  band.pt.play(band.on && !reduced.matches && !document.hidden);
}

function applyAll(l) {
  look = l;
  for (const band of bands) apply(band, l);
}

function refresh() {
  request = null;
  loadLook().then((l) => { if (l) applyAll(l); });
}

// Appends the layer to a tab view; call once per view, after its mount.
// opts.above: a selector the layer stops above (Files stops at its storage
// band). opts.short: a lower band (Logs). Neither: the default band.
export function mountTabParticles(view, opts = {}) {
  const host = h('div', {
    class: 'tab-particles' + (opts.short ? ' short' : '') + (opts.above ? ' fit' : ''),
    'aria-hidden': 'true',
  });
  view.prepend(host);
  const band = { host, pt: particles(host), on: false, particles: null };
  bands.add(band);

  // Files: the height follows the top of the storage band, so the particles
  // never run behind it. Hidden (desktop) falls back to the CSS band.
  const fit = () => {
    if (!opts.above) return;
    const anchor = view.querySelector(opts.above);
    if (!anchor) return;
    const top = anchor.getBoundingClientRect().top - view.getBoundingClientRect().top;
    host.style.height = top > 24 ? Math.round(top) + 'px' : '';
  };

  const play = () => band.pt.play(band.on && !reduced.matches && !document.hidden);
  const io = new IntersectionObserver((es) => {
    band.on = es[es.length - 1].isIntersecting;
    fit();
    play();
  });
  io.observe(view);
  const fitter = new ResizeObserver(fit);
  fitter.observe(view);
  const anchor = opts.above ? view.querySelector(opts.above) : null;
  if (anchor) fitter.observe(anchor);
  const onVisibility = () => play();
  document.addEventListener('visibilitychange', onVisibility);
  reduced.addEventListener('change', play);

  if (look) apply(band, look); else loadLook().then((l) => { if (l) apply(band, l); });

  return {
    stop() {
      bands.delete(band);
      io.disconnect();
      fitter.disconnect();
      document.removeEventListener('visibilitychange', onVisibility);
      reduced.removeEventListener('change', play);
      band.pt.play(false);
      host.remove();
    },
  };
}

on('look', (d) => {
  if (d && d.particles) applyAll(d); else refresh();
});
on('resync', refresh);
