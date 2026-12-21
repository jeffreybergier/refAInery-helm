// Use NOC's authenticated web listener only. No upstream modules or local bypass.
import { readFile } from 'node:fs/promises';
import { pathToFileURL } from 'node:url';
import { resolve, dirname } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';

const [noc, keyFile, certFile, portValue] = process.argv.slice(2);
const port = Number(portValue);
if (!Number.isInteger(port) || port < 1024 || port > 65535 || port === 8000) process.exit(2);
const token = (await readFile('/dev/stdin', 'utf8')).trim();
if (!/^rfn_[0-9a-f]{64}$/.test(token)) process.exit(2);
const load = file => import(pathToFileURL(resolve(noc, 'source', file)));
const { createPatStore } = await load('pats.js');
const { listenForWeb } = await load('web.js');
const pats = createPatStore(() => [token]);
await pats.refresh();
const session = '1'.repeat(64), room = '!helm:fixture.test';
// --- service-filter fixture: extra provider rooms (additive, distinct ids) ---
const lineRoom = '!helm-line:fixture.test';
const imessageRoom = '!helm-imessage:fixture.test';
// --- end service-filter fixture ---
// 4x4 opaque PNG so artwork pipelines have something real to decode.
const stickerPng = 'iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAEklEQVR4nGO41mn3HxkzkC4AAIqPKcESHzPmAAAAAElFTkSuQmCC';
let revision = 1;
const transcriptCursor = `1.1.${'a'.repeat(64)}.${'b'.repeat(64)}`;
process.on('SIGHUP', () => { ++revision; });
const { openOutbox } = await import(pathToFileURL(resolve(noc, '../refAInery-mess/source/outbox.mjs')));
const outbox = openOutbox(resolve(dirname(keyFile), 'mess-fixture.sqlite'), {
  session: 'helm-test', user: '@fixture:fixture.test', getTarget: id => id === room ? { id } : null,
  dispatch: async () => { console.log('Fixture MESS effect'); return '$helm-outbox'; },
});
const floorOperations = new Map();
function floorMutation(method, input) {
  const wire = JSON.stringify(input);
  const existing = floorOperations.get(input.operationId);
  if (existing) return existing.wire === wire ? { result: existing.result } : { status: 409 };
  const result = method === 'floor.submit'
    ? { requestId: 'request-helm', runId: null, status: 'queued' }
    : { requestId: 'request-helm', runId: 'run-helm', replyAccepted: true };
  floorOperations.set(input.operationId, { result, wire });
  return { result };
}
const hub = {
  status: async () => ({ available: true, fixture: true }),
  call: async (method, input) => {
    if (method === 'floor.sessionSnapshot') return { result: { requests: [], rows: [
      { session: { key: session, title: revision === 1 ? 'Fixture FLOOR' : 'Fixture FLOOR updated',
        modified: 500 + revision }, revision: String(revision) },
    ] } };
    if (method === 'floor.sessionOperation' && input.op === 'detail' && input.key === session) {
      const query = new URLSearchParams(input.query);
      if (query.has('after') && query.has('offset')) return { status: 400 };
      const unchanged = query.get('after') === transcriptCursor;
      return { result: { entries: unchanged ? [] : [{ line: 1, title: 'Fixture operator', body: [
        { format: 'plain', text: 'A cached FLOOR transcript' },
      ] }], nextOffset: null, cursor: transcriptCursor, canReply: true,
      ...(query.has('after') && { reset: !unchanged, deltaMore: false }) } };
    }
    if (method === 'floor.submit' ||
        (method === 'floor.sessionOperation' && input.op === 'reply' && input.key === session)) {
      return floorMutation(method, input);
    }
    return { status: 404 };
  },
  callModule: async (module, method, input) => {
    if (module !== 'mess') return { status: 404 };
    if (method === 'mess.conversations') return { result: { conversations: [
      { id: room, title: 'Fixture MESS', provider: 'matrix', account: 'fixture', sendText: true },
      // --- service-filter fixture: conversations spanning LINE and iMessage ---
      { id: lineRoom, title: 'Fixture LINE', provider: 'line', account: 'fixture',
        sendText: true, timestamp: 800 },
      { id: imessageRoom, title: 'Fixture iMessage', provider: 'imessage',
        account: 'fixture', sendText: true, timestamp: 700 },
      // --- end service-filter fixture ---
    ], next: null } };
    // --- service-filter fixture: histories for the extra provider rooms ---
    if (method === 'mess.history' && (input.id === lineRoom || input.id === imessageRoom))
      return { result: { messages: [
        { id: '$helm-svc', sender: 'Fixture sender', timestamp: 610,
          text: 'A cached message for the service filter' },
      ], next: null } };
    // --- end service-filter fixture ---
    if (method === 'mess.history' && input.id === room) return { result: { messages: [
      { id: '$helm-test', sender: 'Fixture sender', timestamp: 600,
        text: 'A cached MESS message',
        parts: [{ text: 'A cached ' }, { emoji: '🎉', available: true },
          { text: 'MESS message' }],
        replyTo: '$helm-root' },
    ], next: null } };
    if (method === 'mess.media') return { result: {
      data: stickerPng, mime: 'image/png', kind: 'sticker', name: 'fixture sticker' } };
    try {
      if (method === 'mess.send') {
        const result = await outbox.send(input);
        // The effect and receipt survive even when the client times out waiting for the ACK.
        if (process.env.HELM_FIXTURE_SLOW_ACK === '1') await delay(9500);
        return { result };
      }
      if (method === 'mess.sendStatus') return { result: outbox.status(input.operationId) };
    } catch (error) { return { status: error.status ?? 503 }; }
    return { status: 404 };
  },
};
const listener = await listenForWeb({
  host: '127.0.0.1', port, pats, hub,
  tls: { key: await readFile(keyFile), cert: await readFile(certFile) },
});
console.log(`Fixture ready on loopback port ${listener.port}`);
process.on('SIGTERM', async () => { await listener.close(); pats.close(); outbox.close(); });
