// Game images under Payloads > Installed: the .ffpkg/.exfat/.ffpfs files ShadowMountPlus mounts, with their
// mounted state and game, upload (streamed, no cap) and delete (docs/remote-api.md "Game images").
import { h, icon, clear, row, skeletonRows, errorState, empty, debounce } from '../../ui/dom.js';
import { t, fmtBytes } from '../../i18n.js';
import { sectionLabel, thumb } from '../../ui/kit.js';
import { get, del } from '../../api.js';
import { on } from '../../sse.js';
import { toast, toastErr } from '../../ui/toast.js';
import { actionSheet, confirmSheet } from '../../ui/sheet.js';
import { withApproval } from '../../ui/approve.js';
import { bigUploadCard } from './bigupload.js';
import { freeBytes, place } from './packages.js';
import { payloads, runStop } from '../payloads.js';

const TYPE = { ufs: t('images.type', { type: 'UFS' }), exfat: t('images.type', { type: 'exFAT' }), pfs: t('images.type', { type: 'PFS' }) };
let box = null, head, card, smBox, listBox, data = null, loading = false, later = 0;

const smPayload = () => payloads.items().find((p) => /shadow.?mount/i.test(p.name));

function paintSm() {
  if (!data) return;
  const run = data.shadowmount_running, p = smPayload();
  clear(smBox, row({ ic: 'disc', t: 'ShadowMountPlus',
    s: run ? t('images.sm.on') : t('images.sm.off'),
    end: run ? h('span', { class: 'pill ok' }, h('span', { class: 'dot on' }), t('common.running'))
      : p ? h('button', { class: 'btn sm primary', type: 'button', onclick: () => { runStop(p, true); setTimeout(load, 3000); } }, icon('play'), h('span', { class: 'lbl', text: t('images.start') }))
        : h('span', { class: 'badge warn', text: t('common.off') }) }));
}

async function remove(im, force) {
  const ok = await confirmSheet({ title: t('payloads.delete.title', { name: im.name }), danger: true, ok: t('common.delete'),
    text: force ? (im.title ? t('images.delete.mounted_as', { title: im.title }) : t('images.delete.mounted'))
      : im.location !== 'internal' ? t('images.delete.drive') : t('images.delete.text') });
  if (!ok) return;
  try {
    await withApproval(() => del(`/images/${im.id}${force ? '?force=1' : ''}`), t('images.reason.delete'));
    data.items = data.items.filter((x) => x.id !== im.id);
    paintList();
    toast(t('payloads.deleted', { name: im.name }), 'ok');
  } catch (e) {
    if (e.code === 'mounted' && !force) return remove({ ...im, mounted: true }, true); // it got mounted meanwhile: second confirm
    if (e.code === 'not_found') load();
    toastErr(e);
  }
}

async function menu(im) {
  const v = await actionSheet({ title: im.title || im.name, text: [im.mounted && im.mount_path, im.folder + '/' + im.name].filter(Boolean).join(' · '), items: [
    { label: t('images.delete'), icon: 'trash', value: 'delete', danger: true, sub: im.mounted ? t('images.delete.mounted.sub') : null },
  ] });
  if (v === 'delete') remove(im, im.mounted);
}

function imageRow(im) {
  const r = row({
    lead: thumb(im.mounted && im.title_id ? `/api/v1/apps/${encodeURIComponent(im.title_id)}/icon` : null, 'disc'),
    t: im.mounted && im.title ? im.title : im.name,
    s: im.mounted ? [im.title_id, im.version].filter(Boolean).join(' · ') || null : null,
    d: [im.mounted && im.title ? im.name : null, TYPE[im.type] || im.type, place(im.location), fmtBytes(im.size)].filter(Boolean).join(' · '),
    tap: () => menu(im), attrs: { 'data-id': im.id }, end: icon('chev', 'i chev'),
  });
  // state under the text, so the long names keep the row's width on phones
  r.querySelector('.tx').append(h('span', { class: 'state' }, im.mounted ? h('span', { class: 'pill ok' }, h('span', { class: 'dot on' }), t('images.mounted')) : h('span', { class: 'pill' }, h('span', { class: 'dot' }), t('images.not_mounted'))));
  return r;
}

function paintList() {
  head.textContent = t('images.title') + (data ? ' · ' + data.items.length : '');
  if (!data) return;
  paintSm();
  clear(listBox, data.items.length ? h('div', { class: 'list' }, data.items.map(imageRow))
    : h('div', { class: 'list' }, empty('disc', t('images.empty'), t('images.empty.text', { folder: data.upload_folder || '/data/homebrew' }))));
}

export async function load() {
  if (loading || !box) return;
  loading = true;
  if (!data) clear(listBox, skeletonRows(2, false));
  try {
    const d = await get('/images');
    data = { ...d, items: d.items || [] };
    paintList();
    card.repaint();
  } catch (e) { if (!data) clear(listBox, errorState(e, load)); else toastErr(e); } finally { loading = false; }
}

const refetch = debounce(() => { if (box && box.isConnected) load(); }, 400);
on('changed', (d) => { if (d.domain === 'images') refetch(); else if (d.domain === 'payloads' && box && box.isConnected) setTimeout(load, 1500); });
on('resync', refetch);

export function imagesSection() {
  if (!box) {
    head = sectionLabel(t('images.title'));
    const folder = () => (data && data.upload_folder) || '/data/homebrew';
    card = bigUploadCard({ key: 'img', ic: 'disc', title: t('images.upload'), path: '/images/upload', exts: ['ffpkg', 'exfat', 'ffpfs'], accept: '.ffpkg,.exfat,.ffpfs',
      reason: t('images.reason.upload'),
      tip: () => t('images.upload.tip', { folder: folder() }),
      free: freeBytes,
      exists: (f) => !!data && data.items.some((x) => x.folder === folder() && x.name === f.name),
      note: (item) => (item && item.scanned === false
        ? h('p', { class: 'hint err', text: t('images.not_scanned', { folder: folder() }) })
        : h('p', { class: 'muted', style: { fontSize: '.875rem' }, text: t('images.mounts_soon') })),
      after: () => { load(); clearTimeout(later); later = setTimeout(load, 15000); } });
    smBox = h('div', { class: 'list' });
    listBox = h('div', { class: 'section' });
    box = h('div', { class: 'section imgs' }, head, card, h('div', { class: 'section' }, smBox), listBox);
  }
  if (!data) load();
  return box;
}
