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
    return {
      run: (...args) => operate(db, ...args),
      async close() { db.close(); release(); await lockRequest; },
    };
  } catch (error) { release(); await lockRequest?.catch(() => {}); throw error; }
}
// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-013, RF-SW-MEDIA-HELM-014, scope=range_end)
