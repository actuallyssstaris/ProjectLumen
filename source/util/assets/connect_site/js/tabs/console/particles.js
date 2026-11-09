// Home's particles as the console draws them, behind the hero's PS5. A port of shellui
// aniketos_shell/home/particle_sim.cpp (built-in styles, run from the preset GET /console/look sends)
// and of home_particles.cpp's picture mode (style 0: the user's own pictures). The console's
// 1920x1080 screen, cropped like the background video (object-fit: cover), stepped 1/60 s at a time
// times the speed setting, like ShellUI's frames. Keep it in step with those files.

const W = 1920, H = 1080, STEP = 1 / 60;
const RAD = Math.PI / 180, PI = 3.14159265;
const AREAS = ['screen', 'top', 'bottom', 'left', 'right', 'box'];

// ---- the simulation (pure; tools compare it with the C++ one) ---------------------------------------

export class Random { // xorshift32, the console's own
  constructor(seed = 0x2545f491) { this.s = seed >>> 0; }
  next() {
    let s = this.s;
    s = (s ^ (s << 13)) >>> 0;
    s = (s ^ (s >>> 17)) >>> 0;
    s = (s ^ (s << 5)) >>> 0;
    this.s = s;
    return (s & 0xffffff) / 16777216;
  }
  between(lo, hi) { return lo + (hi - lo) * this.next(); }
}

const pace = (p) => 0.45 + 0.55 * p.depth; // far ones drift slower
const onScreen = (p) => { const m = p.size + 4; return p.x > -m && p.x < W + m && p.y > -m && p.y < H + m; };
export const turns = (l) => l.spin_min !== 0 || l.spin_max !== 0 || l.rock !== 0 || l.align;

export function layerFor(preset, index, count) { // in float like the console: 93.5/110 vs 0.85f decides
  const f = Math.fround, at = f((index + 0.5) / Math.max(count, 1));
  let total = 0, last = 0;
  for (let i = 0; i < preset.layers.length && preset.layers[i].share > 0; i++) {
    total = f(total + preset.layers[i].share);
    last = i;
    if (at < total) return i;
  }
  return last;
}

function place(p, l, r) {
  const out = p.size * 0.5;
  switch (AREAS.indexOf(l.area)) {
    case 1: p.x = r.between(0, W); p.y = -out; break;
    case 2: p.x = r.between(0, W); p.y = H + out; break;
    case 3: p.x = -out; p.y = r.between(0, H); break;
    case 4: p.x = W + out; p.y = r.between(0, H); break;
    case 5: p.x = r.between(l.x0, l.x1) * W; p.y = r.between(l.y0, l.y1) * H; break;
    default: p.x = r.between(0, W); p.y = r.between(0, H);
  }
}

export function spawn(p, preset, li, r, prewarm) {
  const l = preset.layers[li];
  p.layer = li;
  const nt = Math.max(1, l.textures.length);
  p.texture = Math.min(nt - 1, Math.floor(r.next() * nt));
  const nc = l.colors.length;
  p.color = nc ? l.colors[Math.min(nc - 1, Math.floor(r.next() * nc))] : 0xffffff;
  p.depth = Math.pow(r.next(), Math.max(l.depth_power, 0.1));
  p.size = l.size_min + (l.size_max - l.size_min) * p.depth;
  p.peak = l.opacity_min + (l.opacity_max - l.opacity_min) * p.depth;
  const heading = (l.direction + r.between(-l.spread, l.spread)) * PI / 180;
  const speed = r.between(l.speed_min, l.speed_max) * pace(p);
  p.vx = Math.cos(heading) * speed;
  p.vy = Math.sin(heading) * speed;
  p.sway_x = -Math.sin(heading);
  p.sway_y = Math.cos(heading);
  p.sway_phase = r.between(0, 2 * PI);
  p.sway_hz = l.sway_hz * r.between(0.7, 1.3);
  p.twinkle_phase = r.between(0, 2 * PI);
  p.twinkle_hz = l.twinkle_hz * r.between(0.6, 1.4);
  p.turn = l.spin_min !== 0 || l.spin_max !== 0 ? r.between(0, 360) : 0; // upright unless it spins
  p.angle = p.turn;
  p.spin = r.between(l.spin_min, l.spin_max) * (r.next() < 0.5 ? -1 : 1);
  p.life = r.between(l.life_min, l.life_max);
  p.age = 0;
  place(p, l, r);
  if (!prewarm) return p;
  // somewhere along its way already, where that is still on the screen
  const { x, y, vx, vy } = p, gx = l.gravity_x * pace(p), gy = l.gravity_y * pace(p);
  for (let i = 0; i < 6; i++) {
    const age = r.between(0, p.life);
    p.x = x + vx * age + 0.5 * gx * age * age;
    p.y = y + vy * age + 0.5 * gy * age * age;
    if (onScreen(p)) { p.age = age; p.vx = vx + gx * age; p.vy = vy + gy * age; return p; }
  }
  p.x = x;
  p.y = y;
  return p;
}

export function step(p, preset, s) {
  const l = preset.layers[p.layer], f = pace(p);
  p.age += s;
  p.vx += l.gravity_x * f * s;
  p.vy += l.gravity_y * f * s;
  p.sway_phase += 2 * PI * p.sway_hz * s;
  const sway = l.sway * f * Math.sin(p.sway_phase);
  p.x += (p.vx + p.sway_x * sway) * s;
  p.y += (p.vy + p.sway_y * sway) * s;
  p.twinkle_phase += 2 * PI * p.twinkle_hz * s;
  p.turn = (p.turn + p.spin * s) % 360;
  p.angle = (l.align ? Math.atan2(p.vy, p.vx) * 180 / PI : p.turn) + l.rock * Math.sin(p.sway_phase);
  return p.age < p.life && onScreen(p);
}

export function opacity(p, preset) {
  const l = preset.layers[p.layer];
  const fin = l.fade_in > 0 ? Math.min(1, p.age / l.fade_in) : 1;
  const fout = l.fade_out > 0 ? Math.min(1, (p.life - p.age) / l.fade_out) : 1;
  const dip = l.twinkle * (0.5 + 0.5 * Math.sin(p.twinkle_phase));
  return p.peak * Math.max(0, Math.min(fin, fout)) * (1 - dip);
}

// A tint turned `deg` round the colour wheel; white and grey take the angle's own hue.
export function shiftHue(rgb, deg) { // in float like the console, to the last bit
  const f = Math.fround;
  deg = ((deg % 360) + 360) % 360;
  if (!deg) return rgb;
  const r = f(((rgb >> 16) & 255) / 255), g = f(((rgb >> 8) & 255) / 255), b = f((rgb & 255) / 255);
  const hi = Math.max(r, g, b), lo = Math.min(r, g, b), chroma = f(hi - lo);
  let hue, sat = hi > 0 ? f(chroma / hi) : 0;
  if (sat < f(0.12)) { hue = deg; sat = f(0.45); } else {
    if (hi === r) hue = f(60 * f(f(f(f(g - b) / chroma) + 6) % 6));
    else if (hi === g) hue = f(60 * f(f(f(b - r) / chroma) + 2));
    else hue = f(60 * f(f(f(r - g) / chroma) + 4));
    hue = f(f(hue + deg) % 360);
  }
  const c = f(hi * sat), x = f(c * f(1 - Math.abs(f(f(f(hue / 60) % 2) - 1)))), m = f(hi - c);
  const o = [[c, x, 0], [x, c, 0], [0, c, x], [0, x, c], [x, 0, c], [c, 0, x]][Math.trunc(f(hue / 60)) % 6];
  return o.reduce((v, ch) => (v << 8) | Math.round(f(f(ch + m) * 255)), 0) >>> 0;
}

// Style 0, the user's pictures (home_particles.cpp spawn/animate): most rise out of a source low on
// the right and spread as they go; the rest are scattered and barely move. Untinted, never additive.
export function pictureSpawn(p, dot, r, anywhere) {
  const tau = 6.2832;
  if (r.next() < 0.3) {
    p.x = r.between(0, W);
    p.y = r.between(0, H);
    const a = r.between(0, tau), sp = r.between(2, 9);
    p.vx = Math.cos(a) * sp;
    p.vy = Math.sin(a) * sp;
  } else {
    const a = r.between(-3, -0.14), reach = Math.pow(r.next(), 1.6) * W * 0.85;
    p.x = W * 0.72 + Math.cos(a) * reach;
    p.y = H * 0.95 + Math.sin(a) * reach * 0.8;
    const sp = r.between(6, 26) * (0.35 + reach / W);
    p.vx = Math.cos(a) * sp;
    p.vy = Math.sin(a) * sp * 0.8;
  }
  const depth = Math.pow(r.next(), 1.8);
  p.size = dot ? 5 + depth * 22 : 14 + depth * 62;
  p.peak = dot ? 0.18 + depth * 0.5 : 0.3 + depth * 0.6;
  const k = 0.4 + depth * 0.9;
  p.vx *= k;
  p.vy *= k;
  p.life = r.between(14, 34);
  p.age = anywhere ? r.between(0, p.life) : 0;
  p.sway = r.between(0, tau);
  p.sway_speed = r.between(0.15, 0.5);
  return p;
}

export function pictureStep(p, r, s) {
  p.age += s;
  const m = p.size;
  if (p.age >= p.life || p.x < -m || p.x > W + m || p.y < -m || p.y > H + m) {
    const size = p.size;
    pictureSpawn(p, size < 28 && p.peak < 0.7, r, false);
    p.size = size; // the widget keeps its size
  }
  p.sway += p.sway_speed * s;
  p.x += (p.vx + Math.sin(p.sway) * 4) * s;
  p.y += p.vy * s;
}

export const pictureOpacity = (p) => p.peak * Math.max(0, Math.min(Math.min(1, p.age / 3), Math.min(1, (p.life - p.age) / 3)));

// ---- drawing -----------------------------------------------------------------------------------

const hex = (rgb) => '#' + rgb.toString(16).padStart(6, '0');

// host: the box to fill; returns { set(look.particles) -> on, play(running) }.
export function particles(host) {
  const cv = document.createElement('canvas');
  cv.className = 'ptc';
  host.append(cv);
  const ctx = cv.getContext('2d');
  const st = { key: '', on: false, preset: null, pics: null, list: [], images: new Map(), tints: new Map(),
    hue: 0, rate: 1, run: false, raf: 0, last: 0, acc: 0, w: 0, h: 0, r: null };

  // the texture, tinted by multiplying like PUI's FilterColor
  function tinted(img, rgb) {
    const key = img.src + '|' + rgb;
    let c = st.tints.get(key);
    if (c) return c;
    c = document.createElement('canvas');
    c.width = img.naturalWidth;
    c.height = img.naturalHeight;
    const x = c.getContext('2d');
    x.drawImage(img, 0, 0);
    if (rgb !== 0xffffff) {
      x.globalCompositeOperation = 'multiply';
      x.fillStyle = hex(rgb);
      x.fillRect(0, 0, c.width, c.height);
      x.globalCompositeOperation = 'destination-in';
      x.drawImage(img, 0, 0);
    }
    st.tints.set(key, c);
    return c;
  }

  const ready = (img) => img && img.complete && img.naturalWidth > 0;
  // a layer's texture, or another of its loaded ones (as the console falls back)
  function textureOf(p) {
    const names = st.preset.layers[p.layer].textures;
    for (let i = 0; i < names.length; i++) {
      const img = st.images.get(names[(p.texture + i) % names.length] + '.png');
      if (ready(img)) return img;
    }
    return null;
  }

  function paint() {
    const { w, h } = st;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, cv.width, cv.height);
    if (!st.on || !w) return;
    const dpr = cv.width / w, k = Math.max(w / W, h / H); // cover, centred, like the video
    const ox = (w - W * k) / 2, oy = (h - H * k) / 2;
    for (const p of st.list) {
      let op, img, add = false;
      if (st.preset) {
        op = opacity(p, st.preset);
        img = textureOf(p);
        if (img) img = tinted(img, shiftHue(p.color, st.hue));
        add = st.preset.layers[p.layer].additive;
      } else {
        op = pictureOpacity(p);
        img = ready(p.img) ? p.img : null;
      }
      if (op <= 0.003 || !img) continue;
      const s = p.size * k, x = ox + p.x * k, y = oy + p.y * k;
      if (x + s < 0 || y + s < 0 || x - s > w || y - s > h) continue;
      ctx.globalAlpha = Math.min(1, op);
      ctx.globalCompositeOperation = add ? 'lighter' : 'source-over';
      ctx.setTransform(dpr, 0, 0, dpr, dpr * x, dpr * y);
      if (p.angle) ctx.rotate(p.angle * RAD);
      ctx.drawImage(img, -s / 2, -s / 2, s, s);
    }
    ctx.globalAlpha = 1;
    ctx.globalCompositeOperation = 'source-over';
  }

  function advance(s) {
    if (st.preset) {
      for (const p of st.list) if (!step(p, st.preset, s)) spawn(p, st.preset, p.layer, st.r, false);
    } else for (const p of st.list) pictureStep(p, st.r, s);
  }

  function frame(t) {
    st.raf = 0;
    if (!st.run || !st.on) return;
    st.acc += Math.min(0.1, (t - st.last) / 1000);
    st.last = t;
    for (let n = 0; st.acc >= STEP && n < 6; n++, st.acc -= STEP) advance(STEP * st.rate);
    st.acc = Math.min(st.acc, STEP);
    paint();
    st.raf = requestAnimationFrame(frame);
  }

  function size() {
    const r = host.getBoundingClientRect();
    if (!r.width || (Math.abs(r.width - st.w) < 1 && Math.abs(r.height - st.h) < 1)) return;
    const dpr = Math.min(2, devicePixelRatio || 1);
    st.w = r.width;
    st.h = r.height;
    cv.width = Math.round(r.width * dpr);
    cv.height = Math.round(r.height * dpr);
    paint();
  }
  new ResizeObserver(size).observe(host);

  function load(name, url) {
    let img = st.images.get(name);
    if (img && img.dataset.url === url) return img;
    img = new Image();
    img.decoding = 'async';
    img.dataset.url = url;
    img.onload = () => { if (!st.raf) paint(); };
    img.src = url;
    st.images.set(name, img);
    return img;
  }

  // A new style or count starts over, as the console rebuilds its layer; hue and speed apply at once.
  function set(p) {
    st.on = !!(p && p.enabled);
    cv.classList.toggle('on', st.on);
    if (!st.on) { cancelAnimationFrame(st.raf); st.raf = 0; st.key = ''; paint(); return false; }
    st.hue = Number(p.hue) || 0;
    st.rate = Math.min(300, Math.max(25, Number(p.speed) || 100)) / 100;
    const textures = Array.isArray(p.textures) ? p.textures.filter((t) => t && t.name && t.url) : [];
    for (const t of textures) load(t.name, t.url);
    const count = Math.min(150, Math.max(20, Number(p.count) || 110));
    const preset = p.preset && Array.isArray(p.preset.layers) && p.preset.layers.length ? p.preset : null;
    const key = [p.style, count, preset ? '' : textures.map((t) => t.url).join()].join('|');
    if (key !== st.key) {
      st.key = key;
      st.preset = preset;
      st.r = new Random();
      st.list = [];
      if (preset) {
        for (const l of preset.layers) { l.textures = l.textures || []; l.colors = l.colors || []; }
        for (let i = 0; i < count; i++) st.list.push(spawn({}, preset, layerFor(preset, i, count), st.r, true));
      } else if (textures.length) { // dots are the bulk of it; the symbols stand out among them
        const dots = textures.filter((t) => t.name.includes('dot')), symbols = textures.filter((t) => !t.name.includes('dot'));
        for (let i = 0; i < count; i++) {
          const dot = dots.length > 0 && (!symbols.length || st.r.next() < 0.55);
          const pool = dot ? dots : symbols;
          const img = st.images.get(pool[Math.floor(st.r.next() * pool.length) % pool.length].name);
          st.list.push(Object.assign(pictureSpawn({}, dot, st.r, true), { img }));
        }
      }
    }
    paint();
    play(st.run);
    return true;
  }

  // running: the hero is seen, the tab visible and motion allowed; otherwise a still frame
  function play(running) {
    st.run = running;
    if (running && st.on && !st.raf) { st.last = performance.now(); st.acc = 0; st.raf = requestAnimationFrame(frame); }
    if (!running && st.raf) { cancelAnimationFrame(st.raf); st.raf = 0; }
  }

  return { set, play };
}
