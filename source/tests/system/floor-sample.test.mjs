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
  const active=sessions.find(s=>s.managed?.isRoot && s.job.status==='running');
  assert.equal(sample('floor.sessionOperation',{op:'detail',key:active.key}).result.canReply,false);
  assert.equal(sample('floor.requestState',{id:active.managed.requestId}).result.canSteer,true);
  assert.equal(sample('floor.sessionOperation',{op:'detail',key:sessions.find(s=>!s.managed).key}).result.followup,'idle');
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
    const chart = sample('floor.sessionOperation',{op:'statistics',key:s.key}).result;
    assert.ok(chart.spanMs >= 0);
    for (const d of chart.activity.delegations) assert.ok(!d.endMs || d.startMs <= d.endMs);
    const input = {op:'detail', key:s.key, query:'format=text'};
    const rich = sample('floor.sessionOperation', {...input,query:'format=doc-v1'}).result;
    assert.match(rich.cursor,/^\d+\.\d+\.[\w-]{43}\.[\w-]{43}$/);
    for (const row of rich.entries) for (const part of row.body) {
      assert.equal(part.format,'document');
      assert.equal(part.document.profile,'rf-md-1');
      assert.equal(part.document.bytes,Buffer.byteLength(part.document.markdown));
    }
    const {entries, cursor} = sample('floor.sessionOperation', input).result;
    assert.ok(entries.some(entry => entry.body.some(part => part.text.includes(s.title))));
    assert.deepEqual(sample('floor.sessionOperation', {...input,query:`format=text&after=${cursor}`}).result.entries, []);
  }
  const key = roots.find(s=>s.job.status==='running').key;
  const detail = tier => sample('floor.sessionOperation',{op:'detail',key,query:`tier=${tier}`}).result.entries;
  assert.ok(detail(2).some(e=>e.kind==='answer') && !detail(2).some(e=>e.kind==='call'));
  assert.ok(detail(3).some(e=>e.kind==='call') && detail(4).some(e=>e.kind==='thinking'));
  const stats = sample('floor.sessionOperation',{op:'statistics',key}).result;
  assert.ok(stats.activity.buckets.length && stats.activity.delegations.length);
  assert.equal(stats.rollup.agents.length,5);
  assert.ok(new Set(stats.activity.delegations.map(d=>d.endMs)).size >= 3);
  assert.ok(stats.rollup.usage.records > stats.usage.records);
  assert.deepEqual(sample('floor.sessionSnapshot').result, {rows, requests});
  assert.equal(sample('floor.sessionOperation', {op:'detail', key:'unknown'}).status, 404);
});
