/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// The avatar maker (themes contract r2 7.7; Zhi's openAvatarMaker, avatarLoadVideo, avatarSeek, avatarEncode): a round crop
// of a picture, a GIF or a short video. A picture becomes a 256 px PNG; a GIF goes up whole with its crop in avatarCrop
// ("x,y,side", as Zhi does); a video becomes a looping GIF (gif.js) under 2 MB. Uploaded to /data/AniketosHEN/ShellUI/avatars
// (PUT /themes/avatars/<name>), then the theme's avatar is that file. Our sheet, Zhi's encoder.
import { h, icon } from '../../../ui/dom.js';
import { openSheet, confirmSheet } from '../../../ui/sheet.js';
import { toast, toastErr } from '../../../ui/toast.js';
import { t, fmtBytes } from '../../../i18n.js';
import { enc } from '../../../api.js';
import { sendFile, safeName } from './common.js';
import { setValues, assetsChanged, field } from './state.js';
import { encodeGif } from './gif.js';

const MAX_GIF = 8 << 20, MAX_OUT = 2 << 20, MAX_SECONDS = 4, FPS = 12;
const isGif = (f) => /\.gif$/i.test(f.name) || f.type === 'image/gif';
const isVid = (f) => /\.(mp4|m4v|webm|mov)$/i.test(f.name) || /^video\//.test(f.type);

function loadImage(file) {
  return new Promise((ok, no) => {
    const im = new Image();
    im.onload = () => ok({ el: im, w: im.naturalWidth, h: im.naturalHeight });
    im.onerror = () => no(new Error(t('themes.pic.cant_read')));
    im.src = URL.createObjectURL(file);
  });
}
// Zhi's avatarLoadVideo: recorded .webm files have no duration until the end is reached.
function loadVideo(file) {
  return new Promise((ok, no) => {
    const v = h('video', { muted: true, playsInline: true, preload: 'auto', src: URL.createObjectURL(file) });
    v.onerror = () => no(new Error(t('themes.pic.cant_read')));
    v.onloadeddata = () => {
      v.onloadeddata = null;
      const done = () => ok({ el: v, w: v.videoWidth, h: v.videoHeight, video: true });
      if (Number.isFinite(v.duration) && v.duration > 0.05) return done();
      let settled = false;
      const back = () => { if (settled) return; settled = true; v.onseeked = () => { v.onseeked = null; done(); }; v.currentTime = 0; };
      v.ondurationchange = () => { if (Number.isFinite(v.duration)) back(); };
      setTimeout(back, 3000);
      v.currentTime = 1e7;
    };
  });
}
const seek = (v, s) => new Promise((ok) => { v.onseeked = () => { v.onseeked = null; ok(); }; v.currentTime = s; });

export async function openAvatarMaker() {
  const input = h('input', { type: 'file', accept: 'image/*,video/*,.gif,.png,.jpg,.jpeg,.webp,.mp4,.webm,.mov', class: 'sr' });
  document.body.append(input);
  const file = await new Promise((ok) => { input.onchange = () => ok(input.files[0]); input.click(); setTimeout(() => ok(null), 120000); });
  input.remove();
  if (!file) return;
  if (isGif(file) && file.size > MAX_GIF) { toast(t('themes.avatar.too_big', { size: fmtBytes(MAX_GIF) }), 'err'); return; }
  let m;
  try { m = isVid(file) ? await loadVideo(file) : await loadImage(file); } catch (e) { toastErr(e); return; }
  const crop = { side: Math.min(m.w, m.h), x: (m.w - Math.min(m.w, m.h)) / 2, y: (m.h - Math.min(m.w, m.h)) / 2 };
  const view = h('canvas', { class: 'zt-avc', width: 320, height: 320 });
  const ctx = view.getContext('2d');
  const draw = () => {
    ctx.clearRect(0, 0, 320, 320);
    ctx.save(); ctx.beginPath(); ctx.arc(160, 160, 160, 0, Math.PI * 2); ctx.clip();
    ctx.drawImage(m.el, crop.x, crop.y, crop.side, crop.side, 0, 0, 320, 320);
    ctx.restore();
  };
  const full = Math.min(m.w, m.h);
  const zoom = h('input', { type: 'range', min: '1', max: '4', step: '0.01', value: '1', 'aria-label': t('themes.pic.zoom') });
  const clamp = () => { crop.x = Math.max(0, Math.min(m.w - crop.side, crop.x)); crop.y = Math.max(0, Math.min(m.h - crop.side, crop.y)); };
  zoom.addEventListener('input', () => { const cx = crop.x + crop.side / 2, cy = crop.y + crop.side / 2; crop.side = full / Number(zoom.value); crop.x = cx - crop.side / 2; crop.y = cy - crop.side / 2; clamp(); draw(); });
  let drag = null;
  view.addEventListener('pointerdown', (e) => { drag = { x: e.clientX, y: e.clientY, cx: crop.x, cy: crop.y }; view.setPointerCapture(e.pointerId); });
  view.addEventListener('pointermove', (e) => {
    if (!drag) return;
    const k = crop.side / view.getBoundingClientRect().width;
    crop.x = drag.cx - (e.clientX - drag.x) * k; crop.y = drag.cy - (e.clientY - drag.y) * k; clamp(); draw();
  });
  view.addEventListener('pointerup', () => { drag = null; });
  const dur = m.video ? Math.max(0.1, m.el.duration || 1) : 0;
  const start = h('input', { type: 'range', min: '0', max: String(Math.max(0, dur - 0.1)), step: '0.05', value: '0', 'aria-label': t('themes.avatar.start') });
  const len = h('input', { type: 'range', min: '0.5', max: String(Math.min(MAX_SECONDS, dur || MAX_SECONDS)), step: '0.1', value: String(Math.min(2, dur || 2)), 'aria-label': t('themes.avatar.length') });
  const lenOut = h('span', { class: 'mono', text: Number(len.value).toFixed(1) + ' s' });
  start.addEventListener('input', async () => { await seek(m.el, Number(start.value)); draw(); });
  len.addEventListener('input', () => { lenOut.textContent = Number(len.value).toFixed(1) + ' s'; });
  if (m.video) await seek(m.el, 0);
  draw();
  const name = h('input', { class: 'field', value: safeName(file.name.replace(/\.[^.]*$/, '')).slice(0, 40) || 'avatar', maxlength: 40, 'aria-label': t('themes.avatar.name') });
  const body = h('div', { class: 'zt-avmaker' }, view,
    h('label', { class: 'zt-avrow' }, icon('search'), zoom),
    m.video ? [h('label', { class: 'zt-avrow' }, h('span', { text: t('themes.avatar.start') }), start), h('label', { class: 'zt-avrow' }, h('span', { text: t('themes.avatar.length') }), len, lenOut)] : null,
    h('label', { class: 'zt-avrow' }, h('span', { text: t('themes.avatar.name') }), name),
    h('p', { class: 'muted', text: isGif(file) ? t('themes.avatar.gif') : m.video ? t('themes.avatar.video') : t('themes.avatar.still') }));
  const go = await openSheet({ title: t('themes.avatar.make'), body, actions: [{ label: t('themes.avatar.save'), cls: 'primary', value: true }, { label: t('common.cancel'), cls: 'outline', value: false }] });
  if (!go) return;
  const base = safeName(name.value.trim() || 'avatar').replace(/\.+$/, '') || 'avatar';
  let blob, out, cropText = '';
  try {
    if (isGif(file)) { blob = file; out = base + '.gif'; cropText = [crop.x, crop.y, crop.side].map(Math.round).join(','); }
    else if (!m.video) {
      const cv = h('canvas', { width: 256, height: 256 });
      cv.getContext('2d').drawImage(m.el, crop.x, crop.y, crop.side, crop.side, 0, 0, 256, 256);
      blob = await new Promise((ok) => cv.toBlob(ok, 'image/png'));
      out = base + '.png';
    } else {
      toast(t('themes.avatar.making'), '', 2400);
      const t0 = Number(start.value), n = Math.max(2, Math.round(Number(len.value) * FPS));
      const raw = [];
      const cv = h('canvas', { width: 256, height: 256 }), c2 = cv.getContext('2d', { willReadFrequently: true });
      for (let i = 0; i < n; i++) {
        await seek(m.el, Math.min(dur - 0.01, t0 + i / FPS));
        c2.drawImage(m.el, crop.x, crop.y, crop.side, crop.side, 0, 0, 256, 256);
        raw.push(c2.getImageData(0, 0, 256, 256).data.slice());
      }
      // Zhi's avatarEncode: smaller sizes first, then every other frame, until it fits
      let frames = raw.map((data) => ({ data, delay: 1000 / FPS })), gif = null;
      for (let round = 0; round < 4 && !gif; round++) {
        for (const size of [256, 224, 192, 160, 128]) {
          const scaled = size === 256 ? frames : frames.map((f) => ({ data: scale(f.data, 256, size), delay: f.delay }));
          const g = encodeGif(scaled, size);
          if (g.length <= MAX_OUT) { gif = g; break; }
        }
        frames = frames.filter((_, i) => i % 2 === 0).map((f) => ({ data: f.data, delay: f.delay * 2 }));
        if (frames.length < 2) break;
      }
      if (!gif) throw new Error(t('themes.avatar.too_long'));
      blob = new Blob([gif], { type: 'image/gif' });
      out = base + '.gif';
    }
    const send = (replace) => sendFile('PUT', '/themes/avatars/' + enc(out), new File([blob], out, { type: blob.type }), replace ? { 'X-Replace': '1' } : null, null);
    try { await send(false); } catch (e) {
      if (e.code !== 'exists' || !(await confirmSheet({ title: t('upload.replace.title'), text: t('upload.replace.text', { name: out }), ok: t('common.replace'), danger: true }))) throw e;
      await send(true);
    }
    const vals = { avatar: out, avatarOn: true };
    if (field('avatarCrop') && field('avatarCrop').supported) vals.avatarCrop = cropText;
    assetsChanged();
    setValues(vals);
    toast(t('themes.avatar.done', { name: out }), 'ok');
  } catch (e) { if (e.code !== 'aborted') toastErr(e); }
}

// Nearest-neighbour downscale of an RGBA square (for the smaller GIF tries).
function scale(src, from, to) {
  const out = new Uint8ClampedArray(to * to * 4), k = from / to;
  for (let y = 0; y < to; y++) for (let x = 0; x < to; x++) {
    const s = ((Math.floor(y * k) * from) + Math.floor(x * k)) * 4, d = (y * to + x) * 4;
    out[d] = src[s]; out[d + 1] = src[s + 1]; out[d + 2] = src[s + 2]; out[d + 3] = src[s + 3];
  }
  return out;
}
