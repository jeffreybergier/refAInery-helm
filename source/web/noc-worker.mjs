import { readNoc } from './noc-protocol.mjs';

// The same served module can run in a dedicated codec worker. No NOC
// context, request URLs, or WASM memory are passed to that worker.
export async function raster(blob, edge) {
  if (typeof createImageBitmap !== 'function' || typeof OffscreenCanvas !== 'function') return null;
  const bitmap = await createImageBitmap(blob, {imageOrientation: 'from-image'});
  try {
    const scale = Math.min(1, edge / Math.max(bitmap.width, bitmap.height));
    const width = Math.max(1, Math.round(bitmap.width * scale));
    const height = Math.max(1, Math.round(bitmap.height * scale));
    const ctx = new OffscreenCanvas(width, height).getContext('2d');
    if (!ctx) return null;
    ctx.drawImage(bitmap, 0, 0, width, height);
    return ctx.getImageData(0, 0, width, height);
  } finally { bitmap.close(); }
}

if (typeof DedicatedWorkerGlobalScope !== 'undefined' && self instanceof DedicatedWorkerGlobalScope) {
  self.onmessage = async ({data: {id, blob, edge}}) => {
    try {
      const image = await raster(blob, edge);
      self.postMessage({id, image}, image ? [image.data.buffer] : []);
    } catch { self.postMessage({id, invalid: true}); }
  };
}

// Deliver HTTP bytes to the shared C transport worker's mailbox. The main
// browser thread does not interpret MESS or FLOOR responses.
export async function request(module, path, body, limit, mailbox, json, intent) {
  const slot = mailbox >>> 2;
  let result;
  try {
    if (!module.nocRevoked && json != null) {
      // The SQLite intent and sending state must reach durable storage first.
      try { await module.flushCache(); } catch { module.storageError(); return; }
    }
    if (!module.nocRevoked) {
      result = await readNoc(path, limit, (chunk, offset) => module.HEAPU8.set(chunk, body + offset), module.nocContext, json, intent);
      if (result.status === 401) module.nocUnauthorized();
    }
  } finally {
    const words = module.HEAP32;
    words[slot + 1] = result?.status ?? 0;
    words[slot + 2] = result?.length ?? 0;
    words[slot + 3] = Number(result?.ok ?? false);
    Atomics.store(words, slot, 1);
    Atomics.notify(words, slot);
  }
}
