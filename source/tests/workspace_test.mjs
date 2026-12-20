import test from 'node:test';
import assert from 'node:assert/strict';
import { timeline, reachable, command, sendOperation, deliveryStatus } from '../web/workspace-model.mjs';

const op = '1797770000000-aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa';
const key = 'b'.repeat(64);

test('timeline joins queued requests and transcripts once, with children under the run', () => {
  const state = { sessions: [
    { key: 'old', title: 'Old', modified: 100, managed: { runId: 'run-a', requestId: 'request-a', isRoot: true },
      job: { receivedAt: '2026-01-01T00:00:00Z' } },
    { key: 'child', title: 'Only child matches', modified: 120, unread: true, managed: { runId: 'run-a' } },
    { key: 'pi', title: 'Ordinary', modified: 130 },
  ], requests: [
    { requestId: 'request-b', status: 'queued', title: 'Waiting for worker', receivedAt: '2026-01-02T00:00:00Z' },
    { requestId: 'request-a', status: 'running', canWrapUp: true },
  ] };
  const rows = timeline(state, { scope: 'managed' });
  assert.deepEqual(rows.map(x => x.key), ['request-b', 'request-a']);
  assert.equal(rows[0].session, undefined);
  assert.equal(rows[1].request.canWrapUp, true);
  assert.deepEqual(rows[1].children.map(x => x.key), ['child']);
  assert.deepEqual(timeline(state, { scope: 'managed', search: 'only child', unread: true }).map(x => x.key), ['request-a']);
  assert.deepEqual(timeline(state, { scope: 'pi' }).map(x => x.key), ['pi']);
});

test('thinking options follow only the selected root graph and tolerate cycles', () => {
  const agents = [{ id: 'a', allowedAgents: ['b'], thinkingLevels: ['low'] },
    { id: 'b', allowedAgents: ['a'], thinkingLevels: ['high'] }, { id: 'c', thinkingLevels: ['off'] }];
  assert.deepEqual(reachable({ agents }, 'a').map(x => x.id), ['a', 'b']);
  assert.deepEqual(reachable({ agents }, 'missing'), []);
});

test('delivery routing preserves exact text and separates durable and non-retryable actions', () => {
  assert.deepEqual(command('reply', { key, text: '  工房\n' }, op), {
    slot: `reply:${key}`, path: `/api/pi-sessions/${key}/reply`, intent: 'reply',
    body: { operationId: op, message: '  工房\n' }, retry: true,
  });
  assert.equal(command('followup', { key, text: 'hi' }, op).retry, false);
  assert.equal(command('mailQueue', { account: 'x', token: 'one' }, op).retry, false);
  const chat = command('chat', { id: '!room:fixture', provider: 'matrix', account: 'a', text: 'exact' }, op);
  assert.equal(chat.probe, `/api/mess/send-status?operationId=${op}`);
  assert.equal(chat.body.text, 'exact');
  assert.throws(() => command('cancel', { id: 'request-../invalid' }, op));
  assert.throws(() => command('reply', { key, text: '   ' }, op));
});

test('unknown outcomes cause no automatic mutation and explicit retry preserves the original bytes', async () => {
  const original = command('reply', { key, text: 'literal' }, op);
  const wire = JSON.stringify(original.body);
  const calls = [];
  const post = async (path, options) => {
    calls.push([path, options.body]);
    return calls.length === 1 ? { status: 504, body: {} } : { status: 202, body: { replyAccepted: true } };
  };
  assert.equal((await sendOperation(original, post)).state, 'unknown');
  assert.equal(calls.length, 1);
  assert.equal((await sendOperation(original, post, { retrying: true })).state, 'accepted');
  assert.deepEqual(calls, [[original.path, wire], [original.path, wire]]);
  const oneShot = command('followup', { key, text: 'literal' }, op);
  assert.equal((await sendOperation(oneShot, post, { retrying: true })).state, 'unknown');
  assert.equal(calls.length, 2);
  assert.equal(deliveryStatus(original, { status: 409, body: {} }).state, 'rejected');
  assert.equal(deliveryStatus(original, { status: 200, body: {} }).state, 'unknown');
  assert.equal(deliveryStatus(original, { status: 401, body: {} }).state, 'unknown');
});

test('chat reconciliation queries the ledger instead of replaying a known send', async () => {
  const chat = command('chat', { id: '!room:fixture', provider: 'matrix', account: 'a', text: 'exact' }, op);
  const calls = [];
  const result = await sendOperation(chat, async (path, options) => {
    calls.push([path, options.method]);
    return { status: 200, body: { status: 'matrix-accepted', eventId: '$ok' } };
  }, { retrying: true });
  assert.deepEqual(calls, [[chat.probe, 'GET']]);
  assert.equal(result.state, 'accepted');
});
