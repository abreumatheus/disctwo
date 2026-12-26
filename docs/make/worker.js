// Writes the .bin file in the background: to `handle`, or to a file called `name` in the browser's private storage.
import { writeBin } from './disc.js';

let cancelled = false;
onmessage = async ({ data: { cancel, disc, handle, name } }) => {
  if (cancel) return void (cancelled = true);
  let last = 0;
  const progress = p => {
    if (cancelled) throw new DOMException('', 'AbortError');
    if (Date.now() - last > 100) last = Date.now(), postMessage({ progress: p });
  };
  let out;
  try {
    if (handle) {
      out = await handle.createWritable();          // nothing shows up under this name until close()
      await writeBin(disc, p => out.write(p), progress);
      postMessage({ finishing: true });
      await out.close();
    } else {
      const file = await (await navigator.storage.getDirectory()).getFileHandle(name, { create: true });
      out = await file.createSyncAccessHandle();
      out.truncate(0);
      let at = 0;
      await writeBin(disc, p => { for (let n = 0; n < p.length;) { const k = out.write(p.subarray(n), { at }); if (!k) throw new DOMException('', 'QuotaExceededError'); n += k, at += k; } }, progress);
      postMessage({ finishing: true });
      out.flush();
      out.close();
    }
    postMessage({ done: true });
  } catch (e) {
    try { await (handle ? out?.abort() : out?.close()); } catch {}
    postMessage({ error: e.name, message: e.message });
  }
};
