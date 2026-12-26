import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { validate, report, pixels, oneEffect } from './evidence.mjs';

const demo = { id: 'HELM-MESS-017', title: 'A <case> & test', requirements: ['RF-SYS-063'], run() {} };
test('reject missing links, duplicate IDs and accidentally empty selections', () => {
  const ids = new Set(['RF-SYS-063']);
  assert.throws(() => validate([], ids));
  assert.throws(() => validate([demo, demo], ids));
  assert.throws(() => validate([demo], new Set()));
  validate([demo], ids);
});
test('a second effect or an unrelated lookup cannot satisfy a lost-ack case', () => {
  const events = [{kind:'send', op:'abc', text:'hello'}, {kind:'effect', op:'abc'}, {kind:'lookup', op:'abc'}];
  oneEffect(events, 'hello', true);
  assert.throws(() => oneEffect([...events, events[1]], 'hello', true));
  assert.throws(() => oneEffect([...events.slice(0,2), {kind:'lookup',op:'other'}], 'hello', true));
});
test('pixel oracle rejects transparent or incorrectly colored artwork', () => {
  assert.equal(pixels([196,48,43,255,196,48,43,0,255,255,255,255], [196,48,43]), 1);
});
test('failure is visible, escaped and distinct from unexecuted platform coverage', async t => {
  const dir = await mkdtemp(join(tmpdir(), 'helm-report-'));
  t.after(() => rm(dir, {recursive:true,force:true}));
  await report(dir, [{...demo, error:'failure <&>', status:'failed', ms:12}], {platform:'wasm'});
  assert.match(await readFile(join(dir,'junit.xml'),'utf8'), /failures="1"/);
  assert.match(await readFile(join(dir,'report.html'),'utf8'), /failure &lt;&amp;&gt;/);
  const result = JSON.parse(await readFile(join(dir,'results.json'),'utf8'));
  assert.equal(result.cases[0].status, 'failed');
  assert.equal(result.platform,'wasm');
});
