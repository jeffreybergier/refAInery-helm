import { createMediaDisk, storageError, podcastWifi, podcastAvailable, podcastPersist } from './media-storage.mjs';
import { createMediaPlayer } from './media-player.mjs';
import { mediaRequest } from './media-http.mjs';

// WASM32 struct offsets are checked in the C translation units. Read u64
// values from shared memory without conversion to JS Number.
export function installMedia(module, decode) {
  const disks = new Map(), players = new Map();
  const view = () => new DataView(module.HEAPU8.buffer);
  const copy = p => ({
    key: [0, 1025, 2050, 3075, 4100].map(offset => decode(p + offset)),
    mime: decode(p + 5125), total: view().getBigUint64(p + 5256, true),
  });
  const artworkKey = p => {
    const id = decode(p + 1025);
    return id ? JSON.stringify([decode(p), id]) : null;
  };
  const u64 = (p, value) => view().setBigUint64(p, value, true);
  const u32 = (p, value) => view().setUint32(p, value, true);
  const ops = ['open', 'close', 'stat', 'write', 'commit', 'discard', 'remove',
    'usage', 'put', 'erase', 'next', 'podcast-available', 'podcast-persist'];
  const scope = () => module.nocContext?.cacheScope;

  module.media = {
    request: (...args) => mediaRequest(module, ...args),
    podcastWifi: () => podcastWifi(),
    async disk(operation, handle, target, data, size, extra, mailbox) {
      let code = 0;
      try {
        const op = ops[operation];
        if (op === 'open') {
          const namespace = decode(target);
          if (!scope() || namespace !== scope()) throw {code: -4};
          disks.set(handle, await createMediaDisk(namespace));
        } else if (op === 'podcast-available') {
          const available = disks.has(handle) ? await podcastAvailable() : -1n;
          view().setBigInt64(extra, available, true);
        } else if (op === 'podcast-persist') {
          code = await podcastPersist(globalThis.navigator?.storage, !!size);
        } else {
          const disk = disks.get(handle);
          if (op === 'close') { await disk.close(); disks.delete(handle); }
          else {
            const arg = operation >= 8 ? decode(target) : target ? copy(target) : undefined;
            const offset = op === 'write' ? view().getBigUint64(extra, true) : undefined;
            // SharedArrayBuffer views are not accepted by Blob/structured clone.
            const input = data ? module.HEAPU8.slice(data, data + size) : new Uint8Array();
            const result = await disk.run(op, arg, offset, input);
            if (op === 'stat') { u64(extra, result.bytes); u32(extra + 8, Number(result.complete)); }
            if (op === 'usage') { u64(extra, result.committed); u64(extra + 8, result.partial); }
            if (op === 'next') {
              if (!result) code = 1;
              else {
                const id = new TextEncoder().encode(result.id);
                if (!id.length || id.length >= 1025 || id.includes(0)) throw {code: -11};
                const bytes = module._malloc(result.data.length || 1);
                if (!bytes) throw {code: -2};
                module.HEAPU8.set(result.data, bytes);
                module.HEAPU8.set(id, extra + 8);
                module.HEAPU8[extra + 8 + id.length] = 0;
                u32(extra, bytes);
                u32(extra + 4, result.data.length);
              }
            }
          }
        }
      } catch (error) { code = storageError(error); }
      finally {
        const slot = mailbox >>> 2;
        const heap = module.HEAP32;
        heap[slot + 1] = code;
        Atomics.store(heap, slot, 1);
        Atomics.notify(heap, slot);
      }
    },
    open(handle) {
      const namespace = scope();
      if (!namespace || !module.canvas?.parentElement) return -4;
      players.set(handle, createMediaPlayer(module.canvas, namespace,
        (...args) => module._rf_web_media_event(handle, ...args)));
      return 0;
    },
    load(handle, id, ptr, start) { players.get(handle).load(id, copy(ptr), start); },
    control(handle, ...args) { return players.get(handle).control(...args); },
    surface(handle, ...args) { players.get(handle).surface(...args); },
    artwork(slot, key, rgba, width, height) {
      let src = null;
      if (rgba && key) {
        try {
          const raster = document.createElement('canvas');
          raster.width = width;
          raster.height = height;
          const image = raster.getContext('2d').createImageData(width, height);
          image.data.set(module.HEAPU8.subarray(rgba, rgba + width * height * 4));
          raster.getContext('2d').putImageData(image, 0, 0);
          src = raster.toDataURL('image/png');
        } catch { /* No usable artwork; retain text metadata. */ }
      }
      for (const player of players.values()) player.artwork(slot, key ? artworkKey(key) : null, src);
    },
    now(handle, ptr) {
      const player = players.get(handle);
      if (!ptr) { player.now(null); return; }
      const words = view();
      player.now({
        id: words.getBigUint64(ptr, true),
        title: decode(ptr + 4108), channel: decode(ptr + 5133), artworkKey: artworkKey(ptr + 2058),
        position: words.getBigInt64(ptr + 6160, true), duration: words.getBigInt64(ptr + 6168, true),
        rate: words.getFloat64(ptr + 6176, true),
        ...Object.fromEntries(['playing', 'play', 'pause', 'seek', 'prev', 'next'].map(
          (name, i) => [name, !!words.getInt32(ptr + 6184 + i * 4, true)])),
      });
    },
    foreground(handle, foreground) { players.get(handle).foreground(!!foreground); },
    unload(handle, id) { players.get(handle).unload(id); },
    close(handle) { players.get(handle).close(); players.delete(handle); },
  };
}
