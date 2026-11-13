/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
// Themes: the pieces every Themes page shares. The credit bar (GPL 7(b): "ZhiThemes by Zhi", marked modified), the ★ mark for
// AniketosHEN's own additions (themes contract 6.3), field and group labels (themes.f.<key>, themes.g.<group>; English from Zhi's
// editor FIELDS_EN / SECTION_EN), the field catalog (GET /themes/fields, cached), raw uploads with PUT/POST and progress,
// and fetch-job polling.
import { h, icon } from '../../../ui/dom.js';
import { t, has } from '../../../i18n.js';
import { get, ApiError, errorText } from '../../../api.js';
import { store } from '../../../store.js';
import { go } from '../../../router.js';

export const CREDIT = 'ZhiThemes by Zhi - modified for AniketosHEN'; // never translated
export const ZHI_URL = 'https://github.com/itsRealZhi/ZhiThemes';

// ★ after a label: an AniketosHEN addition that ZhiThemes does not have.
export const mark = () => h('span', { class: 'zt-ours', title: t('themes.mark.tip'), 'aria-label': t('themes.mark.tip'), role: 'img', text: '★' });
// Label text with the mark when @ours.
export const withMark = (text, ours) => (ours ? [text, ' ', mark()] : text);

// Top of every Themes page: the credit line (a link to ZhiThemes) and the legend of the mark.
export function creditBar() {
  return h('div', { class: 'zt-credit' },
    h('a', { href: ZHI_URL, target: '_blank', rel: 'noopener noreferrer', class: 'zt-cl' }, icon('palette'), h('span', { text: CREDIT })),
    h('span', { class: 'zt-legend', text: t('themes.mark.legend') }));
}

export const crumb = (label, to) => h('div', { class: 'crumb' },
  h('button', { class: 'btn ghost sm', type: 'button', 'aria-label': t('common.back'), onclick: to }, icon('back'), label));
export const toList = () => go('console', 'themes');

// "tileEdgeFadeLeft" -> "Tile edge fade left": the fallback for fields without a translated label.
const words = (key) => key.replace(/^aniketos_/, '').replace(/([a-z0-9])([A-Z])/g, '$1 $2').replace(/^./, (c) => c.toUpperCase())
  .replace(/ ([A-Z])(?=[a-z])/g, (m, c) => ' ' + c.toLowerCase());
export const fieldLabel = (key) => (has('themes.f.' + key) ? t('themes.f.' + key) : words(key));
export const groupKey = (id) => 'themes.g.' + String(id).replace(/[^a-z0-9]+/gi, '_');
export const groupLabel = (id) => (has(groupKey(id)) ? t(groupKey(id)) : words(String(id)));

// The field catalog, once per page load (it only changes with the HEN build).
let catalog = null;
export function fields() {
  if (!catalog) catalog = get('/themes/fields').then((d) => {
    d.byKey = new Map(d.fields.map((f) => [f.key, f]));
    return d;
  }, (e) => { catalog = null; throw e; });
  return catalog;
}

export const assetUrl = (name, kind, file, v) => `/api/v1/themes/${encodeURIComponent(name)}/assets/${kind}/${encodeURIComponent(file)}` + (v ? '?v=' + v : '');
export const proxied = (url) => '/api/v1/themes/web/img?u=' + encodeURIComponent(url);
export const isVideo = (file) => /\.mp4$/i.test(file);
export const isPicture = (file) => /\.(png|jpe?g|gif|webp)$/i.test(file);

// A raw-body request with upload progress (fetch has none): PUT /themes/{n}/assets/... and POST /themes/import.
export function sendFile(method, path, file, headers, onProgress) {
  let x;
  const job = new Promise((resolve, reject) => {
    x = new XMLHttpRequest();
    x.open(method, '/api/v1' + path);
    x.withCredentials = true;
    x.setRequestHeader('X-AK', '1');
    x.setRequestHeader('Content-Type', 'application/octet-stream');
    x.setRequestHeader('X-Filename', encodeURIComponent(file.name || 'file')); // header values must be ASCII; a Blob has no name
    for (const [k, v] of Object.entries(headers || {})) x.setRequestHeader(k, v);
    x.upload.onprogress = (e) => { if (e.lengthComputable && onProgress) onProgress(e.loaded / e.total); };
    x.onerror = () => reject(new ApiError(0, 'network', errorText('network')));
    x.onabort = () => reject(new ApiError(0, 'aborted', errorText('aborted')));
    x.onload = () => {
      let j = {};
      try { j = JSON.parse(x.responseText || '{}'); } catch { /* keep {} */ }
      if (x.status >= 200 && x.status < 300) return resolve(j.data);
      const err = j.error || {};
      if (x.status === 401) store.set('locked', true);
      const e = new ApiError(x.status, err.code, errorText(err.code, err.message));
      e.detail = err;
      reject(e);
    };
    x.send(file);
  });
  job.abort = () => x && x.abort();
  return job;
}

// A server-side download into a theme (POST .../wallpapers/fetch): polls GET /themes/fetch/{job} until it ends.
export async function waitJob(id, onTick) {
  for (;;) {
    await new Promise((r) => setTimeout(r, 800));
    const j = await get('/themes/fetch/' + id);
    if (onTick) onTick(j);
    if (j.state !== 'running') return j;
  }
}


// The server's file rule (ValidAssetName): letters, digits, '.', '-', '_', under 80, no leading '.'.
export function safeName(raw) {
  let n = String(raw).replace(/^.*[\\/]/, '').replace(/[^A-Za-z0-9._-]/g, '_').replace(/^\.+/, '');
  if (n.length > 80) { const m = /\.[^.]{1,7}$/.exec(n); const ext = m ? m[0] : ''; n = n.slice(0, 80 - ext.length) + ext; }
  return n;
}


// Per-device conveniences only (themes contract r2 6.4): every read and write may throw in private mode.
export function lsGet(key) { try { return localStorage.getItem(key); } catch { return null; } }
export function lsSet(key, value) { try { if (value == null) localStorage.removeItem(key); else localStorage.setItem(key, value); return true; } catch { return false; } }

// JSON request that also gives the ETag and, on an error, the server's error object (412 carries the current layout).
export async function jsonEtag(method, path, body, headers) {
  const h = { ...(headers || {}) };
  if (method !== 'GET') h['X-AK'] = '1';
  if (body !== undefined) h['Content-Type'] = 'application/json';
  let res;
  try {
    res = await fetch('/api/v1' + path, { method, headers: h, credentials: 'same-origin', cache: 'no-store', body: body === undefined ? undefined : JSON.stringify(body) });
  } catch { throw new ApiError(0, 'network', errorText('network')); }
  let j = {};
  try { j = JSON.parse((await res.text()) || '{}'); } catch { /* keep {} */ }
  if (res.ok) return { data: j.data, etag: res.headers.get('ETag') || '' };
  const err = j.error || {};
  if (res.status === 401) store.set('locked', true);
  const e = new ApiError(res.status, err.code, errorText(err.code, err.message));
  e.detail = err;
  e.etag = res.headers.get('ETag') || '';
  throw e;
}

export const coverUrl = (file, v) => '/api/v1/themes/covers/' + encodeURIComponent(file) + (v ? '?v=' + v : '');
export const folderIconUrl = (file, v) => '/api/v1/themes/covers/folders/' + encodeURIComponent(file) + (v ? '?v=' + v : '');
export const appIconUrl = (id) => '/api/v1/apps/' + encodeURIComponent(id) + '/icon';
export const markText = (text, ours) => (ours ? text + ' \u2605' : text);
