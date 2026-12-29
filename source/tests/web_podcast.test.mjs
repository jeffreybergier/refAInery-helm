import {createMediaDisk, leasePlayback, storageError, podcastWifi, podcastAvailable, podcastPersist,
  createPodcastMemory} from '../web/media-storage.mjs';
import {createMediaPlayer} from '../web/media-player.mjs';

const max = 32 * 1024 * 1024;
const fixture = {key: ['podcast', 'canonical', 'podcast-stream', 'ref', 'v1'],
  mime: 'audio/wav', total: 4n};
const equal = (actual, expected) => {
  if (actual !== expected) throw Error(`expected ${expected}, got ${actual}`);
};

// @relation(RF-SWT-REC-POD-002, scope=range_start, role=Test)
async function memoryChecks() {
  const memory = createPodcastMemory();
  const a = memory.open('a'), b = memory.open('b');
  const big = {...fixture, key: [...fixture.key.slice(0, -1), 'big'], total: BigInt(max)};
  const bytes = Uint8Array.of(1, 2, 3, 4);
  await a.run('write', fixture, 0n, bytes.subarray(0, 2));
  equal((await a.run('stat', fixture)).bytes, 2n);
  equal(await Promise.resolve().then(() => memory.lease('a', fixture)).catch(storageError), -3);
  equal(await Promise.resolve().then(() => b.run('stat', fixture)).catch(storageError), -3);
  equal(await Promise.resolve().then(() => a.run('commit', fixture)).catch(storageError), -7);
  await a.run('write', fixture, 2n, bytes.subarray(2));
  await a.run('commit', fixture);
  const {blob, release} = memory.lease('a', fixture);
  await a.run('remove', fixture);
  equal(await Promise.resolve().then(() => memory.lease('a', fixture)).catch(storageError), -3);
  equal(await Promise.resolve().then(() => b.run('write', big, 0n, bytes)).catch(storageError), -8);
  equal(new Uint8Array(await blob.arrayBuffer()).join(), '1,2,3,4');
  release();
  await b.run('write', big, 0n, bytes);
  b.close();
  const reopened = memory.open('b');
  equal(await Promise.resolve().then(() => reopened.run('stat', big)).catch(storageError), -3);
  equal(await Promise.resolve().then(() => reopened.run('write', {...big, total: big.total + 1n},
    0n, bytes)).catch(storageError), -8);
  await reopened.run('write', fixture, 0n, bytes);
  await reopened.run('commit', fixture);
  memory.lease('b', fixture).release();
  equal(await Promise.resolve().then(() => reopened.run('stat', fixture)).catch(storageError), -3);
  reopened.close();
  a.close();
}
// @relation(RF-SWT-REC-POD-002, scope=range_end)

const delay = () => new Promise(resolve => setTimeout(resolve, 10));

export async function testPodcastPlatform(activate) {
  const scope = 'podcast-' + crypto.randomUUID();
  const other = scope + '-other';
  const bytes = new Uint8Array(8044).fill(128);
  const h = new DataView(bytes.buffer);
  const text = (at, value) => bytes.set(new TextEncoder().encode(value), at);
  text(0, 'RIFF'); h.setUint32(4, 8036, true); text(8, 'WAVEfmt ');
  h.setUint32(16, 16, true); h.setUint16(20, 1, true); h.setUint16(22, 1, true);
  h.setUint32(24, 8000, true); h.setUint32(28, 8000, true);
  h.setUint16(32, 1, true); h.setUint16(34, 8, true);
  text(36, 'data'); h.setUint32(40, 8000, true);
  const local = {...fixture, key: ['podcast', 'canonical', 'podcast', 'ref', 'v1'],
    total: BigInt(bytes.length)};
  const stream = {...fixture, total: local.total};
  let disk = await createMediaDisk(scope);
  const canvas = document.createElement('canvas');
  document.body.append(canvas);
  const events = [];
  const player = createMediaPlayer(canvas, scope, (...e) => events.push(e));
  const expect = async (id, kind, serial = 0n) => {
    for (let i = 0; i < 300; ++i) {
      const e = events.find(e => e[1] === id && e[0] === kind && e[2] === serial);
      if (e) return e;
      await delay();
    }
    throw Error(`missing load=${id} kind=${kind} serial=${serial}: ${events.map(e => e.slice(0, 3)).join(';')}`);
  };
  // @relation(RF-SWT-REC-POD-002, RF-SWT-HELM-POD-001, scope=range_start, role=Test)
  try {
    await disk.run('write', local, 0n, bytes.subarray(0, 4096));
    await disk.close();
    disk = await createMediaDisk(scope);
    equal((await disk.run('stat', local)).bytes, 4096n);
    equal(await leasePlayback(scope, local).catch(storageError), -3);
    await disk.run('write', local, 4096n, bytes.subarray(4096));
    await disk.run('commit', local);
    equal(await leasePlayback(other, local).catch(storageError), -3);
    equal((await disk.run('usage')).committed, local.total);
    const origin = await navigator.storage.getDirectory();
    const root = await origin.getDirectoryHandle('helm-podcasts-v1');
    let found = false;
    for await (const profile of root.values()) for await (const file of profile.values()) {
      const f = await file.getFile();
      if (f.size === bytes.length) found = true;
    }
    equal(found, true); // media payload is physically in OPFS
    player.load(1n, local, 0n);
    await expect(1n, 0);
    equal(await disk.run('remove', local).catch(storageError), -6); // live OPFS lease
    equal(player.control(1n, 2n, 7, 0n, 0.5, false), 0);
    equal((await expect(1n, 2, 2n))[5], 0.5);
    equal(player.control(1n, 3n, 4, 1000n, 0, false), 0);
    await expect(1n, 2, 3n);
    await delay();
    equal(events.some(e => e[0] === 4 && e[1] === 1n), false); // seek to EOF is not a completion
    equal(player.control(1n, 4n, 4, 500n, 0, false), 0);
    await expect(1n, 2, 4n);
    await activate(() => equal(player.control(1n, 5n, 1, 0n, 0, false), 0));
    await expect(1n, 1, 5n);
    equal(player.control(1n, 6n, 2, 0n, 0, false), 0);
    equal((await expect(1n, 3, 6n))[3] < 1000n, true);
    await delay();
    equal(events.some(e => e[0] === 4 && e[1] === 1n), false);
    await activate(() => equal(player.control(1n, 7n, 1, 0n, 0, false), 0));
    await expect(1n, 1, 7n);
    equal((await expect(1n, 4))[3], 1000n);
    player.unload(1n);
    await disk.run('remove', local);

    await disk.run('write', stream, 0n, bytes);
    await disk.run('commit', stream);
    equal((await disk.run('usage')).committed, 0n);
    player.load(2n, stream, 0n);
    await expect(2n, 0);
    equal(player.control(2n, 4n, 7, 0n, 3, false), 0);
    equal((await expect(2n, 2, 4n))[5], 3);
    await activate(() => equal(player.control(2n, 5n, 1, 0n, 0, false), 0));
    await expect(2n, 1, 5n);
    equal((await expect(2n, 4))[3], 1000n);
    player.unload(2n);
    equal(await disk.run('stat', stream).catch(storageError), -3);
  } finally {
    player.close();
    canvas.remove();
    await disk.run('remove', local);
    await disk.close();
  }
  // @relation(RF-SWT-REC-POD-002, RF-SWT-HELM-POD-001, scope=range_end)
}

if (typeof process !== 'undefined' && process.versions?.node) {
  const {test} = await import('node:test');
  test('podcast stream is profile-isolated, bounded and released', memoryChecks);
  // @relation(RF-SWT-REC-POD-002, scope=range_start, role=Test)
  test('podcast network, quota and browser persistence capabilities are tri-state', async () => {
    equal(podcastWifi({onLine: false, connection: {type: 'wifi'}}), 0);
    equal(podcastWifi({connection: {effectiveType: '4g'}}), -1);
    equal(podcastWifi({connection: {type: 'wifi'}}), 1);
    equal(podcastWifi({connection: {type: 'cellular'}}), 0);
    equal(await podcastAvailable({estimate: async () => ({quota: 100, usage: 20})}), 80n);
    equal(await podcastAvailable({estimate: async () => ({quota: 100})}), -1n);
    equal(await podcastPersist({persisted: async () => false}, false), 0);
    equal(await podcastPersist({persist: async () => true}, true), 1);
    equal(await podcastPersist({persist: async () => {throw Error();}}, true), -1);
  });
  // @relation(RF-SWT-REC-POD-002, scope=range_end)
}
