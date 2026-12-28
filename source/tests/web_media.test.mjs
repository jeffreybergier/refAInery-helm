import { createMediaDisk, leaseMedia } from '../web/media-storage.mjs';
import { createMediaPlayer } from '../web/media-player.mjs';
import { readMedia } from '../web/media-http.mjs';

const equal = (actual, expected) => {
  if (actual !== expected) throw new Error(`expected ${expected}, got ${actual}`);
};
const scope = 'test-' + crypto.randomUUID();
const copy = { key: ['rec', 'video', 'rec', 'file', 'revision'], total: 4n, mime: 'audio/wav' };

export async function testStorage() {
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
}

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
