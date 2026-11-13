// Themes editor (★ AniketosHEN, not from ZhiThemes): decodes a DDS texture Home draws (its stock texture, a tile's art) off
// the page's thread, so a 4K BC7 file does not freeze the editor (r4 review 10). In: {id, url}. Out: {id, width, height, data}
// (RGBA, transferred) or {id, error}.
import { decodeDds } from './dds.js';

self.onmessage = async (ev) => {
  const { id, url } = ev.data || {};
  try {
    const r = await fetch(url, { credentials: 'same-origin' });
    if (!r.ok) throw new Error('http ' + r.status);
    const img = decodeDds(await r.arrayBuffer());
    if (!img) throw new Error('unsupported');
    self.postMessage({ id, width: img.width, height: img.height, data: img.data }, [img.data.buffer]);
  } catch (e) {
    self.postMessage({ id, error: String((e && e.message) || e) });
  }
};
