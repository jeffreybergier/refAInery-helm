import test from 'node:test';
import assert from 'node:assert/strict';
import { floorSample } from './floor-sample.mjs';

test('walkthrough separates active requests, grouped runs and standalone sessions', () => {
  const sample = floorSample();
  const {rows, requests} = sample('floor.sessionSnapshot').result;
  const sessions = rows.map(r => r.session);
  const keys = new Map(sessions.map(s => [s.key, s]));
  assert.equal(keys.size, rows.length);
  assert.ok(sessions.some(s => !s.managed));
  assert.ok(requests.some(r => r.status === 'queued' && !r.runId));
  assert.ok(requests.some(r => r.status === 'running' && sessions.some(s => s.managed?.requestId === r.id)));
  const roots = sessions.filter(s => s.managed?.isRoot);
  assert.ok(roots.some(s => s.managed.run.spawned === 17));
  assert.ok(roots.some(s => !s.unread && sessions.some(c => c.managed?.parentKey === s.key && c.unread)));
  for (const s of sessions) {
    assert.match(s.key, /^[0-9a-f]{64}$/);
    if (s.managed && !s.managed.isRoot) {
      const parent = keys.get(s.managed.parentKey);
      assert.equal(parent.managed.runId, s.managed.runId);
      assert.equal(parent.managed.depth + 1, s.managed.depth);
    }
    const input = {op:'detail', key:s.key, query:'format=text'};
    const {entries, cursor} = sample('floor.sessionOperation', input).result;
    assert.ok(entries.some(entry => entry.body.some(part => part.text.includes(s.title))));
    assert.deepEqual(sample('floor.sessionOperation', {...input,query:`format=text&after=${cursor}`}).result.entries, []);
  }
  assert.deepEqual(sample('floor.sessionSnapshot').result, {rows, requests});
  assert.equal(sample('floor.sessionOperation', {op:'detail', key:'unknown'}).status, 404);
});
