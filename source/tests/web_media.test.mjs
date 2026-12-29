import { createMediaDisk, leaseMedia, storageError } from '../web/media-storage.mjs';
import { createMediaPlayer } from '../web/media-player.mjs';
import { readMedia } from '../web/media-http.mjs';

const equal = (actual, expected) => {
  if (actual !== expected) throw new Error(`expected ${expected}, got ${actual}`);
};
const scope = 'test-' + crypto.randomUUID();
const copy = { key: ['rec', 'video', 'rec', 'file', 'revision'], total: 4n, mime: 'audio/wav' };

export async function testStorage(activate) {
  // @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-014, scope=range_start, role=Test)
  const disk = await createMediaDisk(scope);
  try {
    equal(await createMediaDisk(scope).catch(e => e.code), -6);
    equal(await disk.run('write', copy, 1n, Uint8Array.of(1)).catch(e => e.code), -7);
    await disk.run('write', copy, 0n, Uint8Array.of(1, 2));
    equal(await leaseMedia(scope, copy).catch(e => e.code), -3);
    equal(await disk.run('commit', copy).catch(e => e.code), -11);
  } finally { await disk.close(); }
  const reopened = await createMediaDisk(scope);
  try {
    equal((await reopened.run('stat', copy)).bytes, 2n);
    await reopened.run('write', copy, 2n, Uint8Array.of(3, 4));
    const add = IDBObjectStore.prototype.add;
    IDBObjectStore.prototype.add = function (...args) {
      if (this.name === 'chunks' && args[1][1] === '')
        throw new DOMException('fixture quota fault at publication', 'QuotaExceededError');
      return add.apply(this, args);
    };
    try {
      // Fail after the transactional chunk deletion; abort must restore the
      // entire partial, not just its metadata.
      equal(await reopened.run('commit', copy).catch(storageError), -8);
    } finally { IDBObjectStore.prototype.add = add; }
    const partial = await reopened.run('stat', copy);
    equal(partial.bytes, 4n);
    equal(partial.complete, false);
    equal(await leaseMedia(scope, copy).catch(e => e.code), -3);
    await reopened.run('commit', copy);
    await reopened.run('discard', copy);
    await reopened.run('remove', {...copy, key: [...copy.key.slice(0, -1), 'old']});
    const blob = await leaseMedia(scope, copy);
    equal((await reopened.run('usage')).committed, 4n);
    equal(await leaseMedia(scope, {...copy, total: 5n}).catch(e => e.code), -7);
    await reopened.run('put', 'intent', undefined, Uint8Array.of(9));
    equal((await reopened.run('next', '')).data[0], 9);
    equal(await reopened.run('next', 'intent'), undefined);
    await reopened.run('remove', copy);
    equal(await leaseMedia(scope, copy).catch(e => e.code), -3);
    equal([...new Uint8Array(await blob.arrayBuffer())].join(), '1,2,3,4');
  } finally { await reopened.close(); }
  // @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-014, scope=range_end)
  await recoverLegacyCopy();
  await largeLocalFile(activate);
}

async function alterStorage(table, change) {
  const open = indexedDB.open('helm-media-v1-' + scope);
  const db = await new Promise((resolve, reject) => {
    open.onsuccess = () => resolve(open.result);
    open.onerror = () => reject(open.error);
  });
  try {
    const tx = db.transaction(table, 'readwrite');
    await new Promise((resolve, reject) => {
      tx.oncomplete = resolve;
      tx.onabort = () => reject(tx.error);
      change(tx.objectStore(table));
    });
  } finally { db.close(); }
}

// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-014, scope=range_start, role=Test)
async function recoverLegacyCopy() {
  const disk = await createMediaDisk(scope);
  try {
    await disk.run('write', copy, 0n, Uint8Array.of(1, 2));
    await disk.run('write', copy, 2n, Uint8Array.of(3, 4));
    await alterStorage('copies', table => table.put({
      bytes: 4n, total: 4n, mime: copy.mime, complete: true,
    }, copy.key));
    const legacy = await leaseMedia(scope, copy);
    equal((await disk.run('stat', copy)).complete, true);
    equal((await disk.run('stat', copy)).packed, true);
    equal([...new Uint8Array(await legacy.arrayBuffer())].join(), '1,2,3,4');
    await alterStorage('chunks', table => table.delete([copy.key, '']));
    equal(await leaseMedia(scope, copy).catch(e => e.code), -11);
    equal(await disk.run('stat', copy).catch(e => e.code), -11);
    await disk.run('remove', copy);
    await disk.run('write', copy, 0n, Uint8Array.of(1, 2));
    await disk.run('write', copy, 2n, Uint8Array.of(3, 4));
    await alterStorage('chunks', table => table.delete([copy.key, '0000000000000000']));
    equal(await disk.run('stat', copy).catch(e => e.code), -11);
    equal(await disk.run('commit', copy).catch(e => e.code), -11);
    equal(await leaseMedia(scope, copy).catch(e => e.code), -3);
    await disk.run('discard', copy);
  } finally { await disk.close(); }
}
// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-014, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-014, scope=range_start, role=Test)
async function largeLocalFile(activate) {
  const count = 128, size = 256 * 1024;
  const target = {...copy, key: [...copy.key.slice(0, -1), 'large'], total: BigInt(count * size)};
  const bytes = new Uint8Array(size).fill(128);
  const h = new DataView(bytes.buffer);
  const text = (at, value) => bytes.set(new TextEncoder().encode(value), at);
  text(0, 'RIFF'); h.setUint32(4, count * size - 8, true); text(8, 'WAVEfmt ');
  h.setUint32(16, 16, true); h.setUint16(20, 1, true); h.setUint16(22, 1, true);
  h.setUint32(24, 8000, true); h.setUint32(28, 8000, true);
  h.setUint16(32, 1, true); h.setUint16(34, 8, true);
  text(36, 'data'); h.setUint32(40, count * size - 44, true);
  const disk = await createMediaDisk(scope);
  const original = IDBCursor.prototype.continue;
  let visits = 0;
  IDBCursor.prototype.continue = function (...args) {
    if (this.source.name === 'chunks') ++visits;
    return original.apply(this, args);
  };
  const canvas = document.createElement('canvas');
  document.body.append(canvas);
  let player;
  try {
    const start = performance.now();
    for (let i = 0; i < count; ++i) {
      await disk.run('write', target, BigInt(i * size), bytes);
      if (!i) bytes.fill(128, 0, 44);
    }
    const writeMs = performance.now() - start;
    equal(visits, 0);
    const publish = performance.now();
    await disk.run('commit', target);
    const commitMs = performance.now() - publish;
    equal(visits, count);
    const prepare = performance.now();
    const blob = await leaseMedia(scope, target);
    equal(blob.size, count * size);
    equal(visits, count); // no chunk cursor work at time of play
    const leaseMs = performance.now() - prepare;
    const events = [];
    const expect = async kind => {
      for (let n = 0; n < 500 && !events.includes(5); ++n) {
        if (events.includes(kind)) return;
        await new Promise(resolve => setTimeout(resolve, 10));
      }
      throw new Error(`large file missing player event ${kind}: ${events}`);
    };
    player = createMediaPlayer(canvas, scope, kind => events.push(kind));
    const metadata = performance.now();
    player.load(1n, target, 0n);
    await expect(0);
    const readyMs = performance.now() - metadata;
    let playAt;
    await activate(() => {
      playAt = performance.now();
      equal(player.control(1n, 1n, 1, 0n, 0, false), 0);
    });
    await expect(1);
    equal(visits, count);
    document.body.dataset.largeMedia = JSON.stringify({count, bytes: count * size, visits,
      writeMs, commitMs, leaseMs, readyMs, activationToPlayMs: performance.now() - playAt});
  } finally {
    player?.close();
    canvas.remove();
    IDBCursor.prototype.continue = original;
    await disk.run('remove', target);
    await disk.close();
  }
}
// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-014, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-010, scope=range_start, role=Test)
export async function testHTTP() {
  const context = {cacheScope: 'fixture'};
  const headers = {'Content-Range': 'bytes 0-1/4', ETag: '"rev"', 'Content-Length': '2'};
  const fetcher = async (path, opts) => {
    equal(path, '/api/file');
    equal(opts.credentials, 'same-origin');
    equal(opts.redirect, 'error');
    equal(opts.headers.Range, 'bytes=0-1');
    equal(opts.headers['If-Range'], '"rev"');
    equal(opts.headers['X-RefAInery-Cache-Scope'], 'fixture');
    return new Response(Uint8Array.of(10, 20), {status: 206, headers});
  };
  const pull = (limit, fetch = fetcher, signal) =>
    readMedia('/api/file', 'bytes=0-1', '"rev"', limit, context, signal, fetch);
  const response = await pull(2);
  equal(response.status, 206);
  equal(response.headers[1], '"rev"');
  equal(response.body.join(), '10,20');
  equal(await pull(1).catch(() => false), false);
  equal(await pull(2, async () => new Response('ab', {
    headers: {...headers, ETag: '"rev", "other"'},
  })).catch(() => false), false);
  equal(await readMedia('/api/%2e%2e/other', null, null, 2, context, undefined,
    async () => new Response('ok')).catch(() => false), false);
  const controller = new AbortController();
  controller.abort();
  equal(await pull(2, fetcher, controller.signal).catch(() => false), false);
}
// @relation(RF-SWT-MEDIA-HELM-010, scope=range_end)

const wait = () => new Promise(resolve => setTimeout(resolve, 0));

// @relation(RF-SWT-MEDIA-HELM-014, RF-SWT-MEDIA-HELM-016, RF-SWT-MEDIA-HELM-018, RF-SWT-MEDIA-HELM-023, RF-SWT-MEDIA-HELM-027, scope=range_start, role=Test)
export async function testPlayer(activate) {
  // One second of silence; no protected or external media.
  const bytes = new Uint8Array(8044);
  const view = new DataView(bytes.buffer);
  const text = (at, s) => bytes.set(new TextEncoder().encode(s), at);
  const u32 = (at, n) => view.setUint32(at, n, true);
  const u16 = (at, n) => view.setUint16(at, n, true);
  text(0, 'RIFF'); u32(4, 8036); text(8, 'WAVEfmt '); u32(16, 16);
  u16(20, 1); u16(22, 1); u32(24, 8000); u32(28, 8000); u16(32, 1);
  u16(34, 8); text(36, 'data'); u32(40, 8000); bytes.fill(128, 44);
  const audio = {...copy, key: [...copy.key.slice(0, -1), 'wav'], total: BigInt(bytes.length)};
  const disk = await createMediaDisk(scope);
  try {
    await disk.run('write', audio, 0n, bytes.subarray(0, 4096));
    await disk.run('write', audio, 4096n, bytes.subarray(4096));
    await disk.run('commit', audio);
  } finally { await disk.close(); }
  const events = [];
  const canvas = document.createElement('canvas');
  const host = document.createElement('div');
  host.append(canvas);
  document.body.append(host);
  const player = createMediaPlayer(canvas, scope, (...args) => events.push(args));
  const expect = async kind => {
    for (let i = 0; i < 200 && !events.some(e => e[0] === kind); i++) {
      await new Promise(resolve => setTimeout(resolve, 10));
    }
    const event = events.find(e => e[0] === kind);
    if (!event) throw new Error(`missing event ${kind}: ${events.map(e => e[0])}`);
    return event;
  };
  try {
    player.load(9007199254740993n, audio, 250n);
    equal(events.length, 0);
    const ready = await expect(0);
    equal(ready[1], 9007199254740993n);
    equal(ready[3], 250n);
    equal(events.some(e => e[0] === 1), false);
    player.control(9007199254740993n, 7n, 8, 0n, 0, true);
    player.control(9007199254740993n, 9n, 4, 500n, 0, false);
    for (let i = 0; i < 200 && !events.some(e => e[2] === 9n); i++)
      await new Promise(resolve => setTimeout(resolve, 10));
    equal(events.find(e => e[2] === 9n)?.[3], 500n);
    await activate(() => equal(player.control(9007199254740993n, 11n, 1, 0n, 0, false), 0));
    equal((await expect(1))[2], 11n);
    equal((await expect(4))[3], 1000n);
    player.load(2n, copy, 0n);
    equal((await expect(5))[1], 2n);
    player.load(3n, audio, 0n);
    player.close();
    await wait();
    equal(events.some(e => e[1] === 3n || (e[1] === 2n && e[0] === 4)), false);
  } finally { player.close(); host.remove(); }
}
// @relation(RF-SWT-MEDIA-HELM-014, RF-SWT-MEDIA-HELM-016, RF-SWT-MEDIA-HELM-018, RF-SWT-MEDIA-HELM-023, RF-SWT-MEDIA-HELM-027, scope=range_end)

// The adapter test page supplies a real browser; this component subset also
// runs in the host suite with a small platform boundary fake.
if (typeof process !== 'undefined' && process.versions?.node) {
  const {default: assert} = await import('node:assert/strict');
  const {default: test} = await import('node:test');

  // @relation(RF-SWT-MEDIA-HELM-000, scope=range_start, role=Test)
  test('WASM preview links the shared UI, media lane and session with only web platform units', async () => {
    const {readFile} = await import('node:fs/promises');
    const manifest = (await readFile(new URL('../../scripts/build_wasm_preview.sh',import.meta.url),'utf8'))
      .replace(/\\\n/g,' ');
    const commands = manifest.split('\n');
    const link = commands.find(line => line.startsWith('emcc ') && line.includes('-o "$out/helm.js"'));
    assert.ok(link,'missing preview link command');
    for (const unit of ['source/shared/main.c','source/shared/ui.c','source/shared/media_store.c',
      'source/shared/media_session.c','source/native/noc_worker.c','source/native/media_worker.c',
      'source/native/media_wire.c','source/native/media_catalog.c','source/native/media_device.c']) {
      assert.equal(link.split(/\s+/).filter(word => word===unit).length,1,unit);
    }
    for (const unit of ['dt_core.c', 'dt_util.c']) {
      assert.equal(link.split(/\s+/).filter(word => word === `source/deps/c-dt/${unit}`).length, 1, unit);
    }
    assert.ok(link.includes('--extern-pre-js "$src/c-dt-notice.js"'), 'missing c-dt notice in shipped JS');
    const web = commands.filter(line => line.startsWith('emcc '))
      .flatMap(line => line.match(/source\/web\/\S+\.c\b/g) ?? []).sort();
    assert.deepEqual(web,['source/web/media_adapter.c','source/web/noc_platform.c']);
    assert.doesNotMatch(link,/source\/(?:iOS\/|native\/media_(?:host|storage)\.c)/);
    const assets = commands.find(line => line.startsWith('cp source/web/index.html '));
    assert.ok(assets);
    assert.deepEqual((assets.match(/source\/web\/media-\S+\.mjs\b/g) ?? []).sort(),
      ['source/web/media-bridge.mjs','source/web/media-http.mjs',
        'source/web/media-player.mjs','source/web/media-storage.mjs']);
  });
  // @relation(RF-SWT-MEDIA-HELM-000, scope=range_end)

  function platform() {
    const document = new EventTarget();
    document.hidden = false;
    let video;
    document.createElement = () => {
      video = Object.assign(new EventTarget(), {
        style: {}, currentTime: 0, duration: 10, playbackRate: 1,
        pause() {}, load() {}, remove() {}, removeAttribute() {},
        async requestFullscreen() {
          document.fullscreenElement = this;
          document.dispatchEvent(new Event('fullscreenchange'));
        },
      });
      return video;
    };
    document.exitFullscreen = async () => {
      document.fullscreenElement = null;
      document.dispatchEvent(new Event('fullscreenchange'));
    };
    const system = {setActionHandler() {}, setPositionState() {}};
    for (const [name, value] of Object.entries({document, navigator: {mediaSession: system},
      MediaMetadata: class { constructor(metadata) { Object.assign(this, metadata); } }})) {
      Object.defineProperty(globalThis, name, {value, configurable: true});
    }
    const events = [];
    const canvas = {width: 320, height: 480, after() {}};
    const player = createMediaPlayer(canvas, 'profile', (...args) => events.push(args), async () => new Blob());
    player.surface(0, 0, 320, 200, true);
    player.load(1n, {}, 0n);
    video.dispatchEvent(new Event('loadedmetadata'));
    return {player, system, events, document};
  }

  // @relation(RF-SWT-MEDIA-HELM-013, scope=line, role=Test)
  test('browser quota failure is no-space, not the legacy positive DOMException code', () => {
    assert.equal(storageError(new DOMException('full', 'QuotaExceededError')), -8);
  });

  // @relation(RF-SWT-MEDIA-HELM-025, scope=range_start, role=Test)
  test('system metadata updates on late cached artwork and removes it on eviction', () => {
    const {player, system} = platform();
    try {
      const art = 'data:image/png;base64,AA==';
      player.now({id: 1n, title: 'Fixture', artworkKey: 'rca_fixture'});
      assert.equal(system.metadata.artwork.length, 0);
      player.artwork(0, 'rca_other', art);
      assert.equal(system.metadata.artwork.length, 0);
      player.artwork(0, 'rca_fixture', art);
      assert.equal(system.metadata.artwork[0].src, art);
      player.artwork(0, null, null);
      assert.equal(system.metadata.artwork.length, 0);
    } finally { player.close(); }
  });
  // @relation(RF-SWT-MEDIA-HELM-025, scope=range_end)

  // @relation(RF-SWT-MEDIA-HELM-016, scope=range_start, role=Test)
  test('browser-initiated fullscreen dismissal notifies the same load', async () => {
    const {player, events, document} = platform();
    try {
      player.now({id: 1n});
      assert.equal(player.control(1n, 1n, 9, 0n, 0, true), 0);
      await document.exitFullscreen();
      const dismissals = events.filter(e => e[0] === 8 && e[7] === 9);
      assert.equal(dismissals.length, 1);
      assert.equal(dismissals[0][1], 1n);
    } finally { player.close(); }
  });
  // @relation(RF-SWT-MEDIA-HELM-016, scope=range_end)

  // @relation(RF-SWT-MEDIA-HELM-022, RF-SWT-MEDIA-HELM-023, RF-SWT-MEDIA-HELM-024, scope=range_start, role=Test)
  test('hidden queue advance reuses the one element authorized by the first gesture', async () => {
    let gesture = false;
    const mounted = new Set();
    class Video extends EventTarget {
      style = {};
      paused = true;
      ended = false;
      currentTime = 0;
      duration = 4;
      playbackRate = 1;
      async play() {
        if (gesture) this.authorized = true;
        if (!this.authorized) throw new DOMException('Tap required', 'NotAllowedError');
        this.paused = false;
      }
      pause() { this.paused = true; }
      removeAttribute() { this.src = ''; }
      load() { this.currentTime = 0; this.ended = false; }
      remove() { mounted.delete(this); }
      end() {
        this.currentTime = this.duration;
        this.ended = this.paused = true;
        this.dispatchEvent(new Event('ended'));
      }
    }
    const document = Object.assign(new EventTarget(), {hidden: false, createElement: () => new Video()});
    for (const [key, value] of Object.entries({document, navigator: {}})) {
      Object.defineProperty(globalThis, key, {configurable: true, value});
    }
    const events = [];
    const canvas = {width: 320, height: 480, after(video) { mounted.add(video); }};
    let resolveNext;
    const next = new Promise(resolve => { resolveNext = resolve; });
    const player = createMediaPlayer(canvas, 'fixture', (...event) => {
      events.push(event);
      if (event[0] === 4 && event[1] === 1n) {
        player.unload(1n);
        player.load(2n, 'next', 0n);
      }
      if (event[0] === 0 && event[1] === 2n) player.control(2n, 2n, 1, 0n, 0, false);
    }, (_, copy) => copy === 'next' ? next : new Blob());
    try {
      player.load(1n, 'first', 0n);
      await wait();
      const [first] = mounted;
      const outgoingURL = first.src;
      first.dispatchEvent(new Event('loadedmetadata'));
      await wait();
      gesture = true;
      assert.equal(player.control(1n, 1n, 1, 0n, 0, false), 0);
      gesture = false;
      await wait();
      assert.ok(events.some(e => e[0] === 1 && e[1] === 1n));
      document.hidden = true;
      player.foreground(false);
      first.end();
      await wait();
      assert.equal(first.src, '');
      await assert.rejects(fetch(outgoingURL));
      assert.equal(mounted.size, 1);
      resolveNext(new Blob());
      await wait();
      const [second] = mounted;
      second.dispatchEvent(new Event('loadedmetadata'));
      await wait();
      assert.ok(events.some(e => e[0] === 1 && e[1] === 2n), 'next item starts without a new gesture');
      assert.equal(second, first);
      // A queued notification without an ended resource must not end the new load.
      second.dispatchEvent(new Event('ended'));
      await wait();
      assert.ok(!events.some(e => e[0] === 4 && e[1] === 2n));
      const nextURL = second.src;
      player.unload(2n);
      assert.equal(second.paused, true);
      assert.equal(second.src, '');
      await assert.rejects(fetch(nextURL));
    } finally { player.close(); }
    assert.equal(mounted.size, 0);
  });
  // @relation(RF-SWT-MEDIA-HELM-022, RF-SWT-MEDIA-HELM-023, RF-SWT-MEDIA-HELM-024, scope=range_end)
}
