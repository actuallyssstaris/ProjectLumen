// REST client for /api/v1 (docs/remote-api.md). One envelope: {data} or {error:{code,message}}.
import { store } from './store.js';
import { t, has, lang } from './i18n.js';

const BASE = '/api/v1';

export class ApiError extends Error {
  constructor(status, code, message, retryAfter) {
    super(message || code || t('errors.request_failed'));
    this.status = status;
    this.code = code || 'error';
    this.retryAfter = retryAfter || 0;
  }
}

// The site's own wording for these codes in every language. Other codes: English keeps the server's message (it names
// the exact thing); other languages show errors.<code>, or the server's message when the code has no translation.
const OWN = new Set(['network', 'shellui_unavailable', 'shellui_timeout', 'console_only', 'pin_locked', 'rate_limited', 'bad_response', 'aborted']);
export const errorText = (code, server) =>
  ((OWN.has(code) || !server || lang() !== 'en-US') && has('errors.' + code) ? t('errors.' + code) : server);

async function parse(res) {
  const text = await res.text();
  if (!text) return {};
  try { return JSON.parse(text); } catch { return { error: { code: 'bad_response' } }; }
}

export async function api(method, path, body, { signal } = {}) {
  const headers = {};
  if (method !== 'GET') headers['X-AK'] = '1';
  if (body !== undefined) headers['Content-Type'] = 'application/json';
  let res;
  try {
    res = await fetch(BASE + path, {
      method, headers, signal, credentials: 'same-origin', cache: 'no-store',
      body: body === undefined ? undefined : JSON.stringify(body),
    });
  } catch (e) {
    if (e.name === 'AbortError') throw e;
    throw new ApiError(0, 'network', errorText('network'));
  }
  const j = await parse(res);
  if (res.ok) return j.data;
  const err = j.error || {};
  const retry = Number(res.headers.get('Retry-After')) || err.retry_in || 0;
  const e = new ApiError(res.status, err.code, errorText(err.code, err.message), retry);
  if (res.status === 401 && path !== '/session') store.set('locked', true);
  throw e;
}

export const get = (p, o) => api('GET', p, undefined, o);
export const post = (p, b = {}) => api('POST', p, b);
export const patch = (p, b) => api('PATCH', p, b);
export const put = (p, b) => api('PUT', p, b);
export const del = (p) => api('DELETE', p);
export const enc = encodeURIComponent;

// Raw-body upload with progress (fetch has no upload progress).
export function upload(path, file, extraHeaders, onProgress) {
  return new Promise((resolve, reject) => {
    const x = new XMLHttpRequest();
    x.open('POST', BASE + path);
    x.withCredentials = true;
    x.setRequestHeader('X-AK', '1');
    x.setRequestHeader('Content-Type', 'application/octet-stream');
    x.setRequestHeader('X-Filename', encodeURIComponent(file.name)); // header values must be ASCII
    for (const [k, v] of Object.entries(extraHeaders || {})) x.setRequestHeader(k, v);
    x.upload.onprogress = (e) => { if (e.lengthComputable) onProgress(e.loaded / e.total); };
    x.onerror = () => reject(new ApiError(0, 'network', errorText('network')));
    x.onabort = () => reject(new ApiError(0, 'aborted', errorText('aborted')));
    x.onload = () => {
      let j = {};
      try { j = JSON.parse(x.responseText || '{}'); } catch { /* keep {} */ }
      if (x.status >= 200 && x.status < 300) return resolve(j.data);
      const err = j.error || {};
      if (x.status === 401) store.set('locked', true);
      reject(new ApiError(x.status, err.code, errorText(err.code, err.message)));
    };
    x.send(file);
    upload.current = x;
  });
}
