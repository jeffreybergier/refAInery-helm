import assert from 'node:assert/strict';
import test from 'node:test';
import { readNoc } from '../web/noc-protocol.mjs';

test('browser transport limits writes to authorized scoped MESS text', async t => {
  const calls = [];
  t.mock.method(globalThis, 'fetch', async (url, init) => { calls.push([url, init]); return new Response('{}'); });
  const context = { cacheScope: 'a'.repeat(64), writes: true };
  const send = (path, ctx) => readNoc(path, 100, () => {}, ctx, '{}');
  assert.equal((await send('/api/requests', context)).ok, false);
  assert.equal((await send('/api/mess/send', { ...context, writes: false })).ok, false);
  assert.equal((await send('/api/mess/send', context)).ok, true);
  assert.equal(calls.length, 1);
  assert.equal(calls[0][1].method, 'POST');
  assert.equal(calls[0][1].headers['X-RefAInery-Cache-Scope'], context.cacheScope);
  assert.equal(calls[0][1].headers['X-RefAInery-Request'], 'mess-send');
});
import { feedFrames, applyFloor, transcriptRows, mergeTranscript } from '../web/workspace-protocol.mjs';

const epoch = 'c2294811-ffde-4901-9d21-1c53e5397aa1';
const cursor = seq => `${epoch}:${seq}`;
const keyA = 'a'.repeat(64), keyB = 'b'.repeat(64);
const row = (key, title) => ({ session: { key, title, modified: 42 } });
const snapshot = { cursor: cursor(0), sessions: [row(keyA, '工房')] };
const change = { cursor: cursor(1), removals: [keyA], upserts: [row(keyB, 'Ready')] };

const stream = (str, size = 1) => new ReadableStream({
  start(controller) {
    const bytes = new TextEncoder().encode(str);
    for (let i = 0; i < bytes.length; i += size) controller.enqueue(bytes.slice(i, i + size));
    controller.close();
  },
});
const collect = async (input, limit) => { const out = []; for await (const f of feedFrames(input, limit)) out.push(f); return out; };

test('feed decodes UTF-8 and protocol boundaries across arbitrary chunks', async () => {
  const wire = `retry: 2000\n\nevent: snapshot\ndata: ${JSON.stringify(snapshot)}\n\n: heartbeat\n\nevent: ready\ndata: {"cursor":"${cursor(0)}"}\n\n`;
  assert.deepEqual(await collect(stream(wire)), [
    ['snapshot', snapshot], ['ready', { cursor: cursor(0) }],
  ]);
  await assert.rejects(collect(stream('event: snapshot\ndata: {'), 64), /incomplete/);
  await assert.rejects(collect(stream('a'.repeat(65)), 64), /large/);
});

test('cursor and rows advance together; errors do not change the prior projection', () => {
  const base = applyFloor(null, 'snapshot', snapshot);
  const next = applyFloor(base, 'change', change);
  assert.deepEqual(next, { cursor: cursor(1), rows: [{ key: keyB, title: 'Ready', modified: 42 }] });
  assert.throws(() => applyFloor(base, 'change', { ...change, cursor: cursor(2) }), /gap/);
  assert.throws(() => applyFloor(base, 'change', { ...change, upserts: [row('bad', 'Bad')] }), /session/);
  assert.equal(base.cursor, cursor(0));
  assert.equal(base.rows[0].title, '工房');
  assert.deepEqual(applyFloor(next, 'snapshot', { cursor: cursor(4), sessions: [] }).rows, []);
});

test('transcript normalizes same-line groups without executing content', () => {
  const document = { cursor: 'opaque-branch', nextOffset: 40, entries: [
    { line: 7, title: 'Assistant', body: [{ text: '<img src="https://invalid.test/">' }] },
    { line: 7, title: 'Tool', body: [{ text: '日本語' }] },
  ] };
  assert.deepEqual(transcriptRows(document), { cursor: 'opaque-branch', nextOffset: 40, rows: [
    { id: '7:000000', line: 7, name: 'Assistant', text: '<img src="https://invalid.test/">' },
    { id: '7:000001', line: 7, name: 'Tool', text: '日本語' },
  ] });
  assert.throws(() => transcriptRows({ ...document, nextOffset: -1 }), /transcript/);
});

test('catch-up keeps loaded history, moves the older offset, and never merges a reset', () => {
  const item = line => ({ id: `${line}:000000`, line, name: 'Test', text: `${line}` });
  const prior = { cursor: 'before', nextOffset: 4, rows: [item(9), item(8), item(7), item(6)] };
  const newer = { cursor: 'after', nextOffset: null, rows: [item(11), item(10)] };
  const appended = mergeTranscript(prior, newer, 'delta');
  assert.deepEqual(appended.rows.map(x => x.line), [11, 10, 9, 8, 7, 6]);
  assert.equal(appended.nextOffset, 6);
  const older = { cursor: 'after', nextOffset: null, rows: [item(5)] };
  assert.deepEqual(mergeTranscript(appended, older, 'older').rows.map(x => x.line), [11, 10, 9, 8, 7, 6, 5]);
  assert.throws(() => mergeTranscript(prior, older, 'older'), /revision/);
  assert.deepEqual(mergeTranscript(prior, older, 'reset'), older);
});
