import assert from 'node:assert/strict';
import test from 'node:test';
import { readNoc, downloadAttachment } from '../web/noc-protocol.mjs';

test('attachment download waits for activation and releases a private byte snapshot',async()=>{
  let blob,release,clicks=0;
  const anchor={click(){ clicks++; }};
  const env={navigator:{userActivation:{isActive:false}},document:{createElement:()=>anchor},
    URL:{createObjectURL(value){blob=value;return 'blob:test';},revokeObjectURL(url){assert.equal(url,'blob:test');blob=null;}},
    setTimeout(fn){ release=fn; }};
  const bytes=new Uint8Array(new SharedArrayBuffer(3)); bytes.set([1,0,255]);
  assert.equal(downloadAttachment('日本.zip',bytes,false,env),'confirm');
  assert.equal(clicks,0); assert.equal(blob,undefined);
  env.navigator.userActivation.isActive=true;
  assert.equal(downloadAttachment('日本.zip',bytes,true,env),'started');
  bytes.fill(0);
  assert.equal(anchor.download,'日本.zip'); assert.equal(anchor.href,'blob:test'); assert.equal(clicks,1);
  assert.equal(blob.type,'application/octet-stream');
  assert.deepEqual([...new Uint8Array(await blob.arrayBuffer())],[1,0,255]);
  release(); assert.equal(blob,null);
});
import { request, raster } from '../web/noc-worker.mjs';

// @relation(RF-SWT-HELM-IMG-003, scope=line, role=Test)
test('image bridge distinguishes unavailable codecs from rejected input and closes bitmaps', async t => {
  const oldBitmap = globalThis.createImageBitmap, oldCanvas = globalThis.OffscreenCanvas;
  t.after(() => { globalThis.createImageBitmap = oldBitmap; globalThis.OffscreenCanvas = oldCanvas; });
  globalThis.createImageBitmap = undefined;
  assert.equal(await raster({}, 128), null);
  let closed = 0;
  globalThis.createImageBitmap = async (file, options) => {
    assert.equal(options.imageOrientation, 'from-image');
    if (file.invalid) throw new Error('corrupt');
    return {...file, close() { ++closed; }};
  };
  globalThis.OffscreenCanvas = class {
    getContext() { return {drawImage() {}, getImageData(x,y,w,h) { return [w,h]; }}; }
  };
  assert.deepEqual(await raster({width:384,height:216},128), [128,72]);
  assert.deepEqual(await raster({width:10,height:8},128), [10,8]);
  await assert.rejects(raster({invalid:true},128), /corrupt/);
  assert.equal(closed,2);
});
import { readMedia } from '../web/media-http.mjs';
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

const context = {cacheScope: 'a'.repeat(64)};

test('FLOOR waits for a slow snapshot instead of accepting a reset alone', async t => {
  t.mock.timers.enable({apis: ['setTimeout']});
  const encoder = new TextEncoder();
  const reset = 'event: reset\ndata: {}\n\n';
  const snapshot = 'event: snapshot\ndata: {"sessions":[]}\n\nevent: ready\ndata: {}\n\n';
  let finish;
  t.mock.method(globalThis, 'fetch', async (_path, {signal}) => new Response(new ReadableStream({start(stream) {
    stream.enqueue(encoder.encode(reset));
    finish = () => { if (!signal.aborted) { stream.enqueue(encoder.encode(snapshot)); stream.close(); } };
    signal.addEventListener('abort', () => stream.error(signal.reason), {once: true});
  }})));
  let bytes = '';
  const result = readNoc('/api/sync?once=1', 1000, chunk => { bytes += new TextDecoder().decode(chunk); }, context);
  t.mock.timers.tick(2500);
  finish();
  assert.equal((await result).ok, true);
  assert.equal(bytes, reset + snapshot);
});

test('an expired FLOOR response and a stalled photo upload use separate deadlines', async t => {
  t.mock.timers.enable({apis: ['setTimeout']});
  const signals = [];
  t.mock.method(globalThis, 'fetch', async (_path, {signal}) => {
    signals.push(signal);
    return new Response(new ReadableStream({start(stream) {
      signal.addEventListener('abort', () => stream.error(signal.reason), {once: true});
    }}));
  });
  const floor = readNoc('/api/sync?once=1', 1000, () => {}, context);
  const image = readNoc('/api/mess/send-image', 1000, () => {}, context, '{}', 'mess-send-image');
  t.mock.timers.tick(30000);
  assert.equal((await floor).ok, false);
  assert.equal(signals[1].aborted, false);
  t.mock.timers.tick(15000);
  assert.equal((await image).ok, false);
  assert.equal(signals[1].aborted, true);
});

// @relation(RF-SWT-BUNK-SYNC, scope=line, role=Test)
test('contexts without a BUNK grant skip BUNK without losing HELM; authenticated 401 still revokes', async t => {
  const calls = [];
  t.mock.method(globalThis, 'fetch', async (path, init) => {
    calls.push([path, init.headers['X-RefAInery-Cache-Scope']]);
    return new Response(null, {status: path.startsWith('/api/bunk/') ? 401 : 200});
  });
  const module = {HEAP32: new Int32Array(new SharedArrayBuffer(16)),
    nocUnauthorized() { this.nocRevoked = true; }};
  const send = path => request(module, path, 0, 100, 0);
  const bunk = '/api/bunk/sync?from=fixture';
  for (const ctx of [context, {...context, bunk: false}, {...context, bunk: 'true'}]) {
    module.nocContext = ctx;
    await send(bunk);
    assert.equal(module.HEAP32[3], 0);
    assert.ok(!module.nocRevoked);
  }
  await send('/api/context');
  assert.deepEqual(calls, [['/api/context', context.cacheScope]]);
  module.nocContext = {...context, bunk: true};
  await send(bunk);
  assert.deepEqual(calls[1], [bunk, context.cacheScope]);
  assert.equal(module.nocRevoked, true);
});

test('browser transports shared C intents with credential scope, including FLOOR 202 receipts', async t => {
  const calls = [];
  t.mock.method(globalThis, 'fetch', async (url, init) => {
    calls.push([url, init]); return new Response('{}', {status: 202});
  });
  const send = (path, ctx, intent) => readNoc(path, 100, () => {}, ctx, '{}', intent);
  assert.equal((await send('/api/requests', context)).ok, false);
  assert.equal((await send('/api/mess/send', {}, 'mess-send')).ok, false);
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

test('podcast requests share one credential scope and forward the operation intent', async t => {
  const fetch = t.mock.method(globalThis, 'fetch', async () => new Response('{}'));
  for (const [route, intent] of [['/api/rec/play','rec-play'], ['/api/rec/podcast','rec-podcast']]) {
    assert.equal((await readNoc(route, 100, () => {}, undefined, '{}', intent)).ok, false);
    assert.equal((await readNoc(route, 100, () => {}, context, '{}')).ok, false);
    assert.equal((await readNoc(route, 100, () => {}, context, '{}', intent)).ok, true);
    const [path, init] = fetch.mock.calls.at(-1).arguments;
    assert.equal(path, route);
    assert.equal(init.method, 'POST');
    assert.equal(init.headers['X-RefAInery-Request'], intent);
    assert.equal(init.headers['Content-Type'], 'application/json');
  }
  assert.equal(fetch.mock.callCount(), 2);
  const retained = `/api/rec/audio?id=${'a'.repeat(64)}&ref=${'b'.repeat(64)}&offset=0&length=196608&version=`;
  assert.equal((await readMedia(retained, null, null, 100, context)).status, 200);
  const [path, init] = fetch.mock.calls.at(-1).arguments;
  assert.equal(path, retained);
  assert.equal(init.method, 'GET');
  assert.equal(init.headers['X-RefAInery-Cache-Scope'], context.cacheScope);
  assert.equal(init.headers['X-RefAInery-Request'], undefined);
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
