// Opt-in connected WASM tests. Only the disposable NOC fixture receives actions.
import test from 'node:test';
import assert from 'node:assert/strict';
import { withBrowser, match } from './browser.mjs';
import { floorSample } from './floor-sample.mjs';

const enabled = (s,name) => match(s,name,'controls')?.disabled === false;

test('running root can steer but cannot reply; a historical tip is read-only', {timeout:60000}, async()=>{
  const sample=floorSample();
  const floor=(method,input)=>{
    const reply=sample(method,input);
    if (method==='floor.sessionOperation' && input.op==='detail' && reply.result) {
      const pinned=new URLSearchParams(input.query).get('tip');
      reply.result.tips=[{line:23},{line:101}];
      reply.result.latest=101;
      reply.result.tip=Number(pinned || 101);
    }
    return reply;
  };
  await withBrowser(async ({driver:d})=>{
    await d.resize(320,640);
    await d.click('FLOOR'); await d.click(/^Restore offline/);
    await d.click('More');
    const actions=await d.label('Steer agent');
    assert.ok(!match(actions,'Write a reply','controls') && enabled(actions,'Wrap up') && enabled(actions,'Cancel goal'));
    await d.click('Steer agent'); await d.label('Steer instruction');
    await d.click('More'); await d.click('Exit steering');
    await d.click('More'); await d.click('Details & filters');
    await d.click('Live'); await d.label('Run permissions');
    await d.click('View'); await d.click('Branches'); await d.click('Line 23');
    await d.label('Pinned'); await d.click('More');
    const history=await d.label('Details & filters');
    for (const label of ['Steer agent','Wrap up','Cancel goal','Write a reply']) assert.ok(!enabled(history,label),label);
    await d.click('Details & filters'); await d.click('Branches'); await d.click('Latest branch');
    await d.label('Chat'); await d.click('Agents'); await d.click('Selected agent progress');
    await d.label('Objective'); await d.resize(1100,640); await d.label('Agent progress');
    await d.click('Done'); await d.click('Stats'); await d.click('Usage details'); await d.label('Total');
  },{floor});
});

test('Manage confirms bulk read; response details open from Stats', {timeout:45000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(375,640); await d.click('FLOOR'); await d.click('Manage'); await d.label('Coordinator');
    const reads=()=>f.events.filter(e=>e.op==='read');
    await d.click('Mark all read'); await d.press('Enter'); await d.click('Cancel');
    assert.equal(reads().length,0);
    await d.click('Mark all read'); await d.click('Mark all read');
    await d.wait(()=>reads().length===1,'one confirmed read');
    assert.ok(!reads()[0].key);
    await d.click('Fixture FLOOR'); await d.click('Stats'); await d.click('Responses');
    await d.label('Response 1 · line 1'); await d.label('Not recorded');
    assert.equal(reads().length,1);
  });
});
