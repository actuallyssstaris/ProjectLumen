// The PS4/PS5 tag the console draws on its own game tiles, read from it at run time: the PUI icon set's
// iconid_tag_ps4 / iconid_tag_ps5 (black PS4 pill with a faint frame, white PS5 pill; on 11.40 and 13.42).
// The icon font (PS4Icon.ttf) has only a PS4 badge and no PS5 one, so the pictures are used for both.
// Plain text until the picture is in, and for good when the console lacks it.
import { h } from './dom.js';
import { iconUrl } from './ps5icons.js';

export function platformGlyph(platform) {
  const p = String(platform || '').toLowerCase(), label = p.toUpperCase();
  const el = h('span', { class: 'pglyph', role: 'img', 'aria-label': label, title: label, text: label });
  if (p !== 'ps4' && p !== 'ps5') return el;
  const url = iconUrl('tag_' + p), img = new Image();
  img.onload = () => { el.style.backgroundImage = `url("${url}")`; el.classList.add('pimg'); el.textContent = ''; };
  img.src = url;
  return el;
}

// Puts the tag in front of a text line (a row's .s, a page head's .lead); no platform, no tag. Returns @el.
export function prependPlatform(el, platform) {
  if (el && platform) el.prepend(platformGlyph(platform), ' ');
  return el;
}

// Own look, like ps5icons.js: sized to the text around it. The tag lies at (1,19)-(63,45) of the icon's 64x64
// box, so the picture is drawn 64/62 of the span's width, centred, and the span crops it.
document.head.append(h('style', { text: `
.pglyph{display:inline-flex;align-items:center;vertical-align:-.15em;flex-shrink:0;font:700 .75em/1 var(--mono);letter-spacing:.04em}
.pglyph.pimg{height:1.1em;aspect-ratio:62/26;background-position:center;background-size:103.23% auto;background-repeat:no-repeat}` }));
