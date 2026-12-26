import assert from 'node:assert/strict';
import test from 'node:test';
import { readNoc } from '../web/noc-protocol.mjs';
import { request } from '../web/noc-worker.mjs';
import { mirror } from '../web/noc-storage.mjs';

test('quota retry preserves the whole dirty batch and holds dependent flushes', async () => {
  const bytes = new Uint8Array(8 * 1024 * 1024);
  const node = {name: 'helm.sqlite', usedBytes: bytes.length, contents: bytes,
    stream_ops: {write(_stream, buf, off, len, pos) { bytes.set(buf.subarray(off, off + len), pos); return len; }}};
  const root = {contents: {[node.name]: node}};
  const batches = [];
  const db = {transaction() {
    const batch = []; batches.push(batch);
    const tx = {objectStore: () => ({put(value, [, i]) { if (i >= 0) batch.push([i, value[0]]); }})};
    queueMicrotask(() => {
      if (batches.length === 1) { tx.error = new DOMException('full', 'QuotaExceededError'); tx.onabort(); }
      else tx.oncomplete();
    });
    return tx;
  }};
  const retry = Promise.withResolvers(), blocked = Promise.withResolvers();
  const flush = mirror(db, root, () => assert.fail('permanent failure'), () => { blocked.resolve(); return retry.promise; });
  const write = (index, value) => node.stream_ops.write(null, Uint8Array.of(value), 0, 1, index * 65536);
  write(0, 1); write(127, 2);
  const first = flush();
  await blocked.promise;
  write(127, 3); write(64, 4);
  const second = flush();
  assert.equal(batches.length, 1);
  retry.resolve();
  await Promise.all([first, second]);
  assert.deepEqual(batches.at(-1).sort((a, b) => a[0] - b[0]), [[0, 1], [64, 4], [127, 3]]);
});

const context = {cacheScope: 'a'.repeat(64), writes: true};

test('browser transports shared C intents with credential scope, including FLOOR 202 receipts', async t => {
  const calls = [];
  t.mock.method(globalThis, 'fetch', async (url, init) => {
    calls.push([url, init]); return new Response('{}', {status: 202});
  });
  const send = (path, ctx, intent) => readNoc(path, 100, () => {}, ctx, '{}', intent);
  assert.equal((await send('/api/requests', context)).ok, false);
  assert.equal((await send('/api/mess/send', {...context, writes: false}, 'mess-send')).ok, false);
  assert.equal((await send('/api/mess/send', undefined, 'mess-send')).ok, false);
  for (const [route, kind] of [['/api/mess/send','mess-send'], ['/api/requests','submit']]) {
    const result = await send(route, context, kind);
    assert.equal(result.length, 2);
    const [path, init] = calls.at(-1);
    assert.equal(path, route);
    assert.equal(init.method, 'POST');
    assert.equal(init.headers['X-RefAInery-Cache-Scope'], context.cacheScope);
    assert.equal(init.headers['X-RefAInery-Request'], kind);
  }
  assert.equal(calls.length, 2);
});

test('a storage failure blocks POST and releases the C worker mailbox', async t => {
  const fetch = t.mock.method(globalThis, 'fetch', async () => new Response('{}'));
  const module = {HEAP32: new Int32Array(new SharedArrayBuffer(16)), nocContext: context,
    flushCache: async () => { throw new Error('disk full'); }, storageError() { this.nocRevoked = true; }};
  await request(module, '/api/mess/send', 0, 10, 0, '{}', 'mess-send');
  assert.equal(fetch.mock.callCount(), 0);
  assert.equal(module.nocRevoked, true);
  assert.deepEqual([...module.HEAP32], [1,0,0,0]);
});
