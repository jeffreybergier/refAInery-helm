import { readNoc } from './noc-protocol.mjs';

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
