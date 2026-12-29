// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-013, RF-SW-MEDIA-HELM-014, scope=range_start, role=Implementation)
const nameFor = scope => 'helm-media-v1-' + scope;
const max = (1n << 64n) - 1n;
const chunkMax = 256 * 1024;
const fail = code => { throw Object.assign(new Error('HELM media storage'), {code}); };
export const storageError = error => Number.isInteger(error?.code) && error.code < 0 ? error.code :
  ({QuotaExceededError: -8, SecurityError: -10, NotSupportedError: -10}[error?.name] ?? -9);

function result(request) {
  return new Promise((resolve, reject) => {
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
  });
}

async function connect(scope) {
  if (!globalThis.indexedDB) fail(-10);
  const open = indexedDB.open(nameFor(scope), 1);
  open.onupgradeneeded = () => {
    for (const name of ['copies', 'chunks', 'records']) open.result.createObjectStore(name);
  };
  const db = await result(open);
  db.onversionchange = () => db.close();
  return db;
}

async function transact(db, names, write, work) {
  const tx = write ? db.transaction(names, 'readwrite', {durability: 'strict'}) : db.transaction(names);
  const done = new Promise((resolve, reject) => {
    tx.oncomplete = resolve;
    tx.onabort = () => reject(tx.error);
  });
  // A failed request may abort before the work promise returns.
  done.catch(() => {});
  try {
    const value = await work(...names.map(name => tx.objectStore(name)));
    await done;
    return value;
  } catch (error) {
    try { tx.abort(); } catch { /* already ended */ }
    await done.catch(() => {});
    throw error?.name === 'AbortError' && tx.error ? tx.error : error;
  }
}

function scan(request, visit) {
  return new Promise((resolve, reject) => {
    request.onerror = () => reject(request.error);
    request.onsuccess = () => {
      const cursor = request.result;
      if (!cursor) { resolve(); return; }
      try { visit(cursor); cursor.continue(); } catch (error) { reject(error); }
    };
  });
}

const offsetKey = offset => offset.toString(16).padStart(16, '0');
const chunkRange = key => IDBKeyRange.bound([key, ''], [key, []]);
// The empty offset is reserved for the published Blob. Existing databases
// and incomplete transfers keep the same keys and transactional offsets.
const publishedKey = key => [key, ''];

function exact(row, copy) {
  if (row.total !== copy.total || row.mime !== copy.mime) fail(-7);
  if (typeof row.bytes !== 'bigint' || row.bytes <= 0n || row.bytes > row.total ||
      typeof row.complete !== 'boolean' || (row.complete && row.bytes !== row.total) ||
      (row.packed !== undefined && (row.packed !== true || !row.complete))) fail(-11);
  return row;
}

async function checkChunks(chunks, copy, expected, parts) {
  let offset = 0n;
  await scan(chunks.openCursor(chunkRange(copy.key)), cursor => {
    const blob = cursor.value;
    if (!(blob instanceof Blob) || !blob.size || blob.size > chunkMax ||
        cursor.key[1] !== offsetKey(offset)) fail(-11);
    offset += BigInt(blob.size);
    if (offset > expected) fail(-11);
    parts?.push(blob);
  });
  if (offset !== expected) fail(-11);
}

function checkedBlob(blob, copy) {
  if (!(blob instanceof Blob) || blob.type !== copy.mime ||
      !Number.isSafeInteger(blob.size) || BigInt(blob.size) !== copy.total) fail(-11);
  return blob;
}

async function compose(chunks, copy, bytes) {
  const parts = [];
  await checkChunks(chunks, copy, bytes, parts);
  // Blob composition avoids copying media into the JS/WASM heap.
  return checkedBlob(new Blob(parts, {type: copy.mime}), copy);
}

export async function leaseMedia(scope, copy) {
  const db = await connect(scope);
  try {
    return await transact(db, ['copies', 'chunks'], false, async (copies, chunks) => {
      const row = await result(copies.get(copy.key));
      if (!row || !exact(row, copy).complete) fail(-3);
      // The returned Blob is a seekable snapshot, including after removal.
      return row.packed ? checkedBlob(await result(chunks.get(publishedKey(copy.key))), copy) :
        compose(chunks, copy, row.bytes); // read-only fallback for older completed files
    });
  } finally { db.close(); }
}

async function copyOperation(db, op, copy, offset, data) {
  const write = op !== 'stat';
  return transact(db, ['copies', 'chunks'], write, async (copies, chunks) => {
    const key = copy.key;
    const stored = await result(copies.get(key));
    if (op === 'remove' || op === 'discard') {
      if (stored && !!stored.complete === (op === 'remove')) {
        if (stored.total !== copy.total || stored.mime !== copy.mime) fail(-7);
        await result(chunks.delete(chunkRange(key)));
        await result(copies.delete(key));
      }
      return;
    }
    const row = stored ? exact(stored, copy) :
      {bytes: 0n, total: copy.total, mime: copy.mime, complete: false};
    if (op === 'write') {
      if (row.complete || offset !== row.bytes) fail(-7);
      if (!data?.length || data.length > chunkMax || offset + BigInt(data.length) > row.total) fail(-1);
      await result(chunks.add(new Blob([data]), [key, offsetKey(offset)]));
      row.bytes += BigInt(data.length);
      await result(copies.put(row, key));
    } else {
      if (!stored) fail(-3);
      if (row.packed) {
        checkedBlob(await result(chunks.get(publishedKey(key))), copy);
        return row;
      }
      if (op === 'stat') {
        await checkChunks(chunks, copy, row.bytes);
        return row;
      }
      if (row.bytes !== row.total) fail(-11);
      const blob = await compose(chunks, copy, row.bytes);
      // Publication and replacement of the chunks are atomic. An abort
      // leaves all partial bytes and their offset intact for explicit retry.
      await result(chunks.delete(chunkRange(key)));
      await result(chunks.add(blob, publishedKey(key)));
      await result(copies.put({...row, complete: true, packed: true}, key));
    }
  });
}

async function operate(db, op, target, offset, data) {
  switch (op) {
    case 'stat': {
      const row = await copyOperation(db, op, target);
      // Upgrade a verified legacy copy at recovery, not on Play. If storage
      // cannot rewrite it (e.g. quota), the original stays readable.
      if (row.complete && !row.packed)
        await copyOperation(db, 'commit', target).catch(() => {});
      return row;
    }
    case 'write': case 'commit': case 'discard': case 'remove':
      return copyOperation(db, op, target, offset, data);
    case 'usage':
      return transact(db, ['copies'], false, async copies => {
        const usage = {committed: 0n, partial: 0n};
        await scan(copies.openCursor(), ({value: row}) => {
          if (typeof row.bytes !== 'bigint' || row.bytes < 0n) fail(-11);
          const field = row.complete ? 'committed' : 'partial';
          usage[field] += row.bytes;
          if (usage[field] > max) fail(-11);
        });
        return usage;
      });
    case 'put': case 'erase': case 'next':
      return transact(db, ['records'], op !== 'next', async records => {
        if (op === 'put') await result(records.put(data, target));
        else if (op === 'erase') await result(records.delete(target));
        else {
          const cursor = await result(records.openCursor(target ? IDBKeyRange.lowerBound(target, true) : null));
          if (cursor) {
            if (typeof cursor.key !== 'string' || !(cursor.value instanceof Uint8Array)) fail(-11);
            return {id: cursor.key, data: cursor.value};
          }
        }
      });
    default: fail(-1);
  }
}

// @relation(RF-SW-HELM-POD-002, scope=range_start, role=Implementation)
const podcast = (copy, rep = 'podcast') => copy?.key?.[0] === 'podcast' && copy.key[2] === rep;
const streamMax = 32 * 1024 * 1024;

export function podcastWifi(net = globalThis.navigator) {
  if (net?.onLine === false) return 0;
  switch (net?.connection?.type) {
    case 'wifi': return 1;
    case 'cellular': case 'ethernet': case 'bluetooth': case 'wimax': case 'none': return 0;
    default: return -1; // effectiveType measures throughput, not transport
  }
}

export async function podcastAvailable(storage = globalThis.navigator?.storage) {
  try {
    const {quota, usage} = await storage.estimate();
    if (Number.isSafeInteger(quota) && quota >= 0 && Number.isSafeInteger(usage) && usage >= 0)
      return BigInt(Math.max(0, quota - usage));
  } catch { /* estimates are optional */ }
  return -1n;
}

export async function podcastPersist(storage = globalThis.navigator?.storage, request = false) {
  try {
    const result = request ? await storage.persist() : await storage.persisted();
    if (typeof result === 'boolean') return Number(result);
  } catch { /* no permission API/result on this target */ }
  return -1;
}

export function createPodcastMemory() {
  const profiles = new Map();
  let reserved = 0;
  const drop = (entries, key, entry) => {
    entries.delete(key);
    entry.linked = false;
    if (!entry.leases) reserved -= Number(entry.total);
  };
  function identity(copy) {
    if (!podcast(copy, 'podcast-stream')) fail(-1);
    return JSON.stringify([...copy.key, copy.mime, String(copy.total)]);
  }
  return {
    open(scope) {
      const entries = new Map();
      profiles.set(scope, entries);
      return {
        run(op, copy, offset, data) {
          const key = identity(copy);
          let entry = entries.get(key);
          if (op === 'remove' || op === 'discard') {
            if (entry?.complete === (op === 'remove')) drop(entries, key, entry);
          } else if (op === 'write') {
            if (entry?.complete || offset !== (entry?.bytes ?? 0n)) fail(-7);
            if (!data?.length || data.length > chunkMax || offset + BigInt(data.length) > copy.total) fail(-1);
            if (!entry) {
              if (copy.total > BigInt(streamMax - reserved)) fail(-8);
              entry = {total: copy.total, bytes: 0n, complete: false, leases: 0, chunks: [], linked: true};
              entries.set(key, entry);
              reserved += Number(copy.total);
            }
            entry.chunks.push(new Blob([data]));
            entry.bytes += BigInt(data.length);
          } else if (!entry) fail(-3);
          else if (op === 'stat') return {bytes: entry.bytes, complete: entry.complete};
          else if (op === 'commit') {
            if (entry.bytes !== entry.total) fail(-7);
            if (!entry.complete) {
              entry.blob = checkedBlob(new Blob(entry.chunks, {type: copy.mime}), copy);
              entry.chunks = null;
              entry.complete = true;
            }
          } else fail(-1);
        },
        close() {
          for (const [key, entry] of entries) drop(entries, key, entry);
          profiles.delete(scope);
        },
      };
    },
    lease(scope, copy) {
      const key = identity(copy);
      const entries = profiles.get(scope);
      const entry = entries?.get(key);
      if (!entry?.complete) fail(-3);
      ++entry.leases;
      let released = false;
      return {blob: entry.blob, release() {
        if (released) return;
        released = true;
        --entry.leases;
        if (entry.linked) drop(entries, key, entry);
        else if (!entry.leases) reserved -= Number(entry.total);
      }};
    },
  };
}
const memory = createPodcastMemory();

// OPFS locators are internal names, not paths from the feed. IDB stores only
// identity and the durable offset; all podcast payload bytes live in OPFS.
async function nameHash(value) {
  const hash = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(value));
  return [...new Uint8Array(hash)].map(b => b.toString(16).padStart(2, '0')).join('');
}

async function podcastPath(scope, copy) {
  return [await nameHash(nameFor(scope)), await nameHash(JSON.stringify(copy.key))];
}

async function opfsDirectory(profile, create = false) {
  if (!navigator.storage?.getDirectory) fail(-10);
  const root = await navigator.storage.getDirectory();
  const top = await root.getDirectoryHandle('helm-podcasts-v1', {create});
  return top.getDirectoryHandle(profile, {create});
}

async function podcastFile([profile, file]) {
  try {
    return await (await (await opfsDirectory(profile)).getFileHandle(file)).getFile();
  } catch (error) {
    if (error.name === 'NotFoundError') fail(-3);
    throw error;
  }
}

function copyLock(path) { return 'helm-podcasts-v1:' + path.join(':'); }

async function opfsCopy(disk, op, copy, offset, data) {
  const {db, scope} = disk;
  const path = await podcastPath(scope, copy);
  const readRow = () => transact(db, ['copies'], false, copies => result(copies.get(copy.key)));
  const storeRow = row => transact(db, ['copies'], true, copies =>
    result(row ? copies.put(row, copy.key) : copies.delete(copy.key)));
  if (op === 'discard' || op === 'remove') {
    return navigator.locks.request(copyLock(path), {ifAvailable: true}, async lock => {
      if (!lock) fail(-6); // an open player may still be seeking in this file
      const row = await readRow();
      if (row && row.complete !== (op === 'remove')) return;
      if (row && (row.total !== copy.total || row.mime !== copy.mime)) fail(-7);
      try { await (await opfsDirectory(path[0])).removeEntry(path[1]); }
      catch (error) { if (error.name !== 'NotFoundError') throw error; }
      if (row) await storeRow(null);
    });
  }
  const stored = await readRow();
  if (stored && (!stored.opfs || stored.total !== copy.total || stored.mime !== copy.mime)) fail(-7);
  const row = stored?.bytes === 0n ? null : stored ? exact(stored, copy) : null;
  if (op === 'write') {
    if (row?.complete || offset !== (row?.bytes ?? 0n)) fail(-7);
    if (!data?.length || data.length > chunkMax || offset + BigInt(data.length) > copy.total ||
        copy.total > BigInt(Number.MAX_SAFE_INTEGER)) fail(-1);
    // Record the identity before first write, so interrupted attempts can
    // always be retried at zero or cleaned up without adopting alien bytes.
    const next = row ?? {bytes: 0n, total: copy.total, mime: copy.mime, complete: false, opfs: true};
    if (!stored) await storeRow(next);
    await disk.write(path, Number(offset), data);
    await storeRow({...next, bytes: offset + BigInt(data.length)});
    return;
  }
  if (!row) fail(-3);
  const file = await podcastFile(path).catch(error => {
    if (error.code === -3) fail(-11); // known offset, but the payload was evicted
    throw error;
  });
  if (BigInt(file.size) < row.bytes || (row.complete && BigInt(file.size) !== row.bytes)) fail(-11);
  if (op === 'stat') return row;
  if (op !== 'commit') fail(-1);
  if (row.bytes !== row.total) fail(-7);
  if (BigInt(file.size) !== row.total) fail(-11);
  if (!row.complete) await storeRow({...row, complete: true});
}

async function leasePodcast(scope, copy) {
  const path = await podcastPath(scope, copy);
  let release;
  const held = new Promise(resolve => { release = resolve; });
  const blob = await new Promise((resolve, reject) => {
    navigator.locks.request(copyLock(path), {mode: 'shared'}, async () => {
      const db = await connect(scope);
      try {
        const row = await transact(db, ['copies'], false, copies => result(copies.get(copy.key)));
        if (!row?.opfs || !row.complete || !exact(row, copy)) fail(-3);
        const file = await podcastFile(path);
        resolve(checkedBlob(new Blob([file], {type: copy.mime}), copy));
      } finally { db.close(); }
      await held;
    }).catch(reject);
  });
  return {blob, release};
}

export async function leasePlayback(scope, copy) {
  if (podcast(copy, 'podcast-stream')) return memory.lease(scope, copy);
  if (podcast(copy)) return leasePodcast(scope, copy);
  return {blob: await leaseMedia(scope, copy)};
}

/* Sync OPFS access handles are dedicated-worker-only. Reuse this already
 * authorized bundle URL; transfer only the bounded write chunk to the lane. */
if (typeof DedicatedWorkerGlobalScope !== 'undefined' && self instanceof DedicatedWorkerGlobalScope) {
  self.onmessage = async ({data: [profile, file, at, input]}) => {
    let code = 0;
    try {
      const handle = await (await opfsDirectory(profile, true)).getFileHandle(file, {create: true});
      if (!handle.createSyncAccessHandle) fail(-10);
      const access = await handle.createSyncAccessHandle();
      try {
        if (access.getSize() < at) fail(-11);
        access.truncate(at);
        if (access.write(input, {at}) !== input.length) fail(-8);
        access.flush();
      } finally { access.close(); }
    } catch (error) { code = storageError(error); }
    self.postMessage(code);
  };
}

function podcastWriter() {
  let worker, pending;
  const broken = () => {
    worker?.terminate();
    worker = undefined;
    pending?.reject({code: -9});
    pending = undefined;
  };
  return {
    write([profile, file], at, input) {
      if (pending) fail(-6);
      if (!worker) {
        worker = new Worker(import.meta.url, {type: 'module'});
        worker.onerror = worker.onmessageerror = broken;
        worker.onmessage = ({data: code}) => {
          const slot = pending;
          pending = undefined;
          if (code) slot?.reject({code});
          else slot?.resolve();
        };
      }
      return new Promise((resolve, reject) => {
        pending = {resolve, reject};
        try { worker.postMessage([profile, file, at, input]); }
        catch { broken(); }
      });
    },
    close: broken,
  };
}
// @relation(RF-SW-HELM-POD-002, scope=range_end)

export async function createMediaDisk(scope) {
  if (!globalThis.navigator?.locks) fail(-10);
  let release;
  const held = new Promise(resolve => { release = resolve; });
  let lockRequest;
  try {
    await new Promise((resolve, reject) => {
      lockRequest = navigator.locks.request(nameFor(scope), {ifAvailable: true}, lock => {
        if (!lock) { reject(Object.assign(new Error('Media writer busy'), {code: -6})); return; }
        resolve();
        return held;
      });
      lockRequest.catch(reject);
    });
    const db = await connect(scope);
    const streams = memory.open(scope), writer = podcastWriter();
    const disk = {...writer, db, scope};
    return {
      async run(op, target, offset, data) {
        if (['stat', 'write', 'commit', 'discard', 'remove'].includes(op)) {
          if (podcast(target, 'podcast-stream')) return streams.run(op, target, offset, data);
          if (podcast(target)) return opfsCopy(disk, op, target, offset, data);
          if (target?.key?.[2] === 'podcast-stream') fail(-1);
        }
        return operate(db, op, target, offset, data);
      },
      async close() {
        streams.close(); writer.close(); db.close(); release(); await lockRequest;
      },
    };
  } catch (error) { release(); await lockRequest?.catch(() => {}); throw error; }
}
// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-013, RF-SW-MEDIA-HELM-014, scope=range_end)
