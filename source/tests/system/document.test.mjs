// Opt-in: build wasm-preview system-test first, with the sibling SPEC checkout.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import test from 'node:test';
import {withBrowser,match} from './browser.mjs';

// @relation(RF-SW-TEST-HELM-DOC-001, RF-SW-TEST-HELM-DOC-007, RF-SW-TEST-HELM-DOC-012, scope=range_start, role=Test)
test('reference: inline, expand, reflow and return to the same event', {timeout:60000}, async()=>{
  const file=new URL('../../../../refAInery-spec/fixtures/document-read/common.json',import.meta.url);
  const {markdown}=JSON.parse(await readFile(file,'utf8'));
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(320);
    await d.open('Photos');
    const timeline=await d.label(/Read more/);
    assert.ok(match(timeline,'Heading one'));
    await d.click(/Read more/);
    await d.label('Done');
    const full=await d.label('combined');
    assert.ok(match(full,'Heading six'));
    await d.wheel(40000);
    await d.label('End of example.');
    await d.resize(480);
    await d.label('End of example.');
    await d.click('Done');
    await d.resize(320);
    const back=await d.label(/Read more/);
    assert.equal(back.panes.at(-1).pos,timeline.panes.at(-1).pos);
    assert.ok(!f.events.some(e=>e.kind==='effect'));
  },{markdown});
});
// @relation(RF-SW-TEST-HELM-DOC-001, RF-SW-TEST-HELM-DOC-007, RF-SW-TEST-HELM-DOC-012, scope=range_end)
