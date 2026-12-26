// Platform filesystem adapter. SQLite owns the file formats and recovery.
// Mirror only changed blocks of the private MEMFS directory. A flush captures
// database and journal bytes in one JS turn and commits them in one IDB tx.
const blockSize = 65536;
const rootPath = '/cache';
const durable = name => ['helm.sqlite', 'helm.sqlite-journal', 'helm.sqlite-wal'].includes(name);

function openDatabase(name) {
  return new Promise((resolve, reject) => {
    const request = indexedDB.open(name, 1);
    request.onupgradeneeded = () => request.result.createObjectStore('blocks');
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
  });
}

function restore(db, fs) {
  return new Promise((resolve, reject) => {
    const tx = db.transaction('blocks');
    const request = tx.objectStore('blocks').openCursor();
    const files = new Map();
    tx.onabort = () => reject(tx.error);
    tx.oncomplete = () => {
      try {
        for (const file of files.values()) fs.close(file);
        resolve();
      } catch (e) { reject(e); }
    };
    request.onsuccess = () => {
      const cursor = request.result;
      if (!cursor) return;
      try {
        const [name, index] = cursor.key;
        if (!durable(name)) throw new Error('Invalid file');
        if (!files.has(name)) files.set(name, fs.open(`${rootPath}/${name}`, 'w+'));
        const file = files.get(name);
        // Length sorts before the first block. Allocate once on reload.
        if (index === -1) fs.truncate(file.node, cursor.value);
        else fs.write(file, cursor.value, 0, cursor.value.length, index * blockSize);
        cursor.continue();
      } catch { tx.abort(); }
    };
  });
}

export function mirror(db, root, failed, retryQuota) {
  let dirty = new Map();
  let timer, pending, broken = false;
  function fail() {
    if (!broken) failed();
    broken = true;
  }
  function change(node, start, length, truncate = false) {
    if (broken || !durable(node.name)) return;
    const entry = dirty.get(node.name) ?? { node, blocks: new Set(), cut: Infinity };
    entry.node = node;
    if (truncate) entry.cut = Math.min(entry.cut, Math.ceil(start / blockSize));
    for (let i = Math.floor(start / blockSize); i * blockSize < start + length; i++) entry.blocks.add(i);
    dirty.set(node.name, entry);
    timer ??= setTimeout(() => flush().catch(fail), 40);
  }
  function watch(node) {
    const streamOps = node.stream_ops, ops = node.node_ops;
    node.stream_ops = { ...streamOps, write(stream, buf, off, len, pos, own) {
      const n = streamOps.write(stream, buf, off, len, pos, own);
      change(node, pos, n);
      return n;
    } };
    node.node_ops = { ...ops, setattr(file, attrs) {
      const result = ops.setattr(file, attrs);
      if (attrs.size != null) change(node, attrs.size, 0, true);
      return result;
    } };
    return node;
  }
  for (const node of Object.values(root.contents)) watch(node);
  const ops = root.node_ops;
  root.node_ops = { ...ops,
    mknod(...args) { return watch(ops.mknod(...args)); },
    unlink(parent, name) {
      const node = parent.contents[name];
      ops.unlink(parent, name);
      change(node, 0, 0, true);
    },
  };
  async function flush() {
    clearTimeout(timer); timer = undefined;
    if (broken) throw new Error('Storage unavailable');
    // Never issue a dependent batch until the previous commit succeeds.
    // In particular, a quota failure cannot leave holes in a newer image.
    while (pending) await pending;
    if (!dirty.size) return;
    pending = commit().finally(() => { pending = undefined; });
    await pending;
  }
  async function commit() {
    const batch = dirty;
    dirty = new Map();
    let tx;
    try {
      tx = db.transaction('blocks', 'readwrite', { durability: 'strict' });
      const store = tx.objectStore('blocks');
      for (const [name, {node, blocks, cut}] of batch) {
        const removed = root.contents[name] !== node;
        if (cut !== Infinity) store.delete(IDBKeyRange.bound([name, removed ? -1 : cut], [name, Infinity]));
        if (removed) continue;
        store.put(node.usedBytes, [name, -1]);
        for (const i of blocks) {
          const start = i * blockSize;
          if (start < node.usedBytes) store.put(node.contents.slice(start, Math.min(start + blockSize, node.usedBytes)), [name, i]);
        }
      }
      await new Promise((resolve, reject) => {
        tx.oncomplete = () => broken ? reject(new Error('Storage unavailable')) : resolve();
        tx.onabort = () => reject(tx.error);
      });
    } catch (error) {
      try { tx?.abort(); } catch { /* already aborted */ }
      if (!broken && error?.name === 'QuotaExceededError' && retryQuota) {
        // Keep the last committed database intact. Retry from current MEMFS
        // bytes, including truncations and writes made during the abort.
        for (const [name, old] of batch) {
          const entry = dirty.get(name);
          if (!entry) dirty.set(name, old);
          else {
            entry.cut = Math.min(entry.cut, old.cut);
            for (const i of old.blocks) entry.blocks.add(i);
          }
        }
        await retryQuota();
        if (!broken) return commit();
      }
      fail(); throw error;
    }
  }
  globalThis.addEventListener?.('pagehide', () => flush().catch(fail));
  globalThis.document?.addEventListener('visibilitychange', () => { if (document.hidden) flush().catch(fail); });
  db.onversionchange = () => { db.close(); fail(); };
  return flush;
}

export async function mountCache(fs, scope, failed, retryQuota) {
  if (!/^[0-9a-f]{64}$/u.test(scope)) throw new Error('No authenticated cache scope');
  const name = `helm-sqlite-v1-${scope}`;
  // Two in-memory SQLite images must never overwrite each other's pages.
  await new Promise((resolve, reject) => {
    navigator.locks.request(name, { ifAvailable: true }, lock => {
      if (!lock) { reject(new Error('already open')); return; }
      resolve();
      return new Promise(() => {}); // held until this document is destroyed
    }).catch(reject);
  });
  navigator.storage?.persist?.().catch(() => {});
  const db = await openDatabase(name);
  const root = fs.mkdir(rootPath);
  await restore(db, fs);
  return mirror(db, root, failed, retryQuota);
}
