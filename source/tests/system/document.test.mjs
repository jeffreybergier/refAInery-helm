// Run serially with pw and an existing build/wasm-system plus the sibling SPEC checkout.
// Trace markers in this file attest only to the Chromium slices exercised here.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import test from 'node:test';
import {setTimeout as delay} from 'node:timers/promises';
import {withBrowser,match} from './browser.mjs';
import {reading,solidPng} from '../../../scripts/synthetic-hub.mjs';

const fixtureFile = name => new URL(`../../../../refAInery-spec/fixtures/document-read/${name}.json`,import.meta.url);
const {markdown,copy} = JSON.parse(await readFile(fixtureFile('common'),'utf8'));
const done = s => Boolean(match(s,'Done','controls'));
const more = /Read more/;

test('first click after Done opens the selected chat message without a second tap', {timeout:60000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.open('Fixture MESS');
    await d.label('Refused attachment');
    await d.wheel(-4000);
    await d.wait(s=>s.panes.at(-1)?.pos===0,'conversation at top');
    await d.click('The quoted root message');
    await d.label('Done');
    assert.ok((await d.fragment()).endsWith('/~JGhlbG0tcm9vdA'));
    await d.click('Done');
    await d.wait(s=>!done(s) && s.panes.at(-1)?.pos===0,'dismissed at top');
    await d.click('MESS message');
    await d.label('Done');
    assert.ok((await d.fragment()).endsWith('/~JGhlbG0tdGVzdA'));
    noMutation(f);
  },{documentProbe:true});
});

test('MESS ignores clicks and double-clicks beside incoming and outgoing bubbles', {timeout:60000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.open('Fixture MESS');
    await d.label('Refused attachment');
    await d.wheel(-4000);
    const s=await d.wait(s=>s.panes.at(-1)?.pos===0,'conversation at top');
    const fragment=await d.fragment();
    for (const [label,x] of [['The quoted root message',s.width-40],['MESS message',40]]) {
      const l=match(s,label);
      for (const double of [false,true]) {
        await d.at(x,l.y+l.h/2,{double});
        await delay(400);
        assert.ok(!done(await d.state()),`reader opened beside ${label}`);
        assert.equal(await d.fragment(),fragment);
        assert.deepEqual(await d.documentCalls(),[]);
      }
    }
    const root=match(s,'The quoted root message');
    await d.drag(s.width-40,root.y+root.h/2,0,-40);
    await d.wait(s=>!done(s) && s.panes.at(-1)?.pos>0,'scroll from the blank margin');
    noMutation(f);
  },{documentProbe:true});
});

test('MESS bubble padding copies on double-click and expands on single click', {timeout:60000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.open('Fixture MESS');
    await d.label('Refused attachment');
    await d.wheel(-4000);
    const s=await d.wait(s=>s.panes.at(-1)?.pos===0,'conversation at top');
    const l=match(s,'The quoted root message');
    const padding=[l.x-6,l.y+l.h/2];
    await d.at(...padding,{double:true});
    await d.label('Copied');
    await delay(400);
    assert.deepEqual(await d.documentCalls(),write(l.text));
    assert.ok(!done(await d.state()));
    await d.at(...padding);
    await d.label('Done');
    assert.ok((await d.fragment()).endsWith('/~JGhlbG0tcm9vdA'));
    noMutation(f);
  },{documentProbe:true});
});

// A sheet is painted over its timeline; ignore the covered timeline's labels
// even when their coordinates would otherwise qualify as visible.
function body(s) {
  // The timeline no longer has a footer. The modal paints its pinned Done
  // button after the timeline and before the first document row.
  const modal = done(s);
  const header = modal ? s.labels.findLastIndex(l=>l.screen===s.leaf &&
    l.text==='Done' && l.y+l.h/2<44) : -1;
  if (modal && header<0) return [];
  const pane = s.panes.find(p=>p.screen===s.leaf);
  const top = modal ? 44 : pane.top, bottom = modal ? s.height : pane.top+pane.height;
  return s.labels.slice(header+1).filter(l=>l.screen===s.leaf &&
    l.y+l.h/2>=top && l.y+l.h/2<bottom);
}
const find = (s,p) => body(s).find(l=>typeof p==='string' ? l.text===p : p.test(l.text));
const visible = (s,p) => body(s).find(l=>(typeof p==='string' ? l.text===p : p.test(l.text)) &&
  l.x>=0 && l.x+l.w<=s.width);
const show = (d,p) => d.wait(s=>visible(s,p),`visible document run ${p}`);
const point = l => [l.x+Math.min(l.w/2,40),l.y+l.h/2];
const expand = async d => { await d.click(more); await d.label('Done'); };
const openChat = async d => {
  await d.resize(320);
  await d.open('Photos');
  await expand(d);
};

async function tap(d,p,{double=false,denyClipboard=false,expected=[]}={}) {
  const s = await show(d,p), before = await d.documentCalls();
  await d.at(...point(visible(s,p)),{double,denyClipboard});
  if (expected[0]?.[0]==='write')
    await d.label(denyClipboard ? 'Copy failed' : 'Copied');
  // Observe past the single-click deferral window, including negative cases.
  await delay(400);
  assert.deepEqual(await d.documentCalls(),[...before,...expected],`platform dispatch for ${p}`);
  assert.equal((await d.state()).title,s.title);
}
const write = text => [['write',text]];
const link = url => [['open',url,'_blank','noopener,noreferrer']];
const noMutation = f => assert.deepEqual(f.events.filter(e=>
  ['send','effect','floor.submit','rec.read','rec.media'].includes(e.kind) ||
  (e.kind==='floor.sessionOperation' && e.op!=='detail') ||
  (e.kind==='mess.mail' && ['move','flag','draft','review','queue'].includes(e.action))),[]);

// @relation(RF-SW-TEST-HELM-DOC-001, RF-SW-TEST-HELM-DOC-007, RF-SW-TEST-HELM-DOC-012, RF-SYS-TEST-HELM-DOC-001, RF-SYS-TEST-HELM-DOC-007, RF-SYS-TEST-HELM-DOC-012, scope=range_start, role=Test)
test('reference: inline, expand, reflow and return to the same event', {timeout:60000}, async()=>{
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
// @relation(RF-SW-TEST-HELM-DOC-001, RF-SW-TEST-HELM-DOC-007, RF-SW-TEST-HELM-DOC-012, RF-SYS-TEST-HELM-DOC-001, RF-SYS-TEST-HELM-DOC-007, RF-SYS-TEST-HELM-DOC-012, scope=range_end)

// @relation(RF-SYS-TEST-DOC-003, RF-SYS-TEST-HELM-DOC-004, RF-SYS-TEST-HELM-DOC-008, RF-SYS-TEST-HELM-DOC-009, scope=range_start, role=Test)
test('reference blocks copy exactly, report denied writes, and keep tasks inert', {timeout:60000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await openChat(d);
    const head = await show(d,'wrapped example link');
    const headings = body(head).filter(l=>/^Heading /.test(l.text));
    assert.deepEqual(headings.map(l=>l.text),['one','two','three','four','five','six'].map(n=>'Heading '+n));
    assert.ok(headings.every((l,i)=>i===0 || l.size<headings[i-1].size && l.y>headings[i-1].y));
    for (const p of ['combined','emphasis','inline','Soft break and hard','line; *literal* & entity.'])
      assert.ok(find(head,p),p);
    await tap(d,'wrapped example link',{double:true,expected:write(copy[0].text)});
    await tap(d,'combined',{double:true,denyClipboard:true,expected:write(copy[0].text)});
    await tap(d,'wrapped example link',{expected:link('https://example.invalid/guide')});
    await d.wheel(670);
    const list = await show(d,/^First item/);
    assert.ok(find(list,'Inner quote').x>find(list,'Outer quote').x);
    for (const task of ['☑','☐']) {
      const marker=find(list,task);
      assert.deepEqual([marker.w,marker.h],[10,10]);
      assert.ok(find(list,'3.').y<find(list,task).y && find(list,task).y<find(list,'4.').y);
      await tap(d,task);
      await show(d,task);
    }
    await tap(d,/^First item/,{double:true,expected:write(copy[1].text)});
    await tap(d,/^const marks/,{double:true,expected:write(copy[2].text)});
    await d.wheel(670);
    await tap(d,'Tea',{double:true,expected:write(copy[3].text)});
    await d.wheel(40000);
    const tail = await show(d,'End of example.');
    for (const p of ['indented *literal*', /^unclosed \*literal\*/, /External alt/, /<b>literal tag<\/b>/, /graph TD; One-->Two;/])
      assert.ok(find(tail,p),String(p));
    noMutation(f);
  },{markdown,documentProbe:true});
});
// @relation(RF-SYS-TEST-DOC-003, RF-SYS-TEST-HELM-DOC-004, RF-SYS-TEST-HELM-DOC-008, RF-SYS-TEST-HELM-DOC-009, scope=range_end)

// @relation(RF-SYS-TEST-HELM-DOC-010, scope=range_start, role=Test)
test('every wrapped run dispatches the safe URL; rejected targets do not dispatch', {timeout:60000}, async()=>{
  const text = 'guide one two three four five six seven eight nine ten eleven twelve thirteen fourteen';
  const url = 'https://example.invalid/safe';
  const blocked = [
    ['script','JaVaScRiPt:alert%281%29)'], ['disguised','jav&#x61;script:noop'],
    ['file','file:///synthetic.txt'], ['data','data:text/plain,x'], ['internal','/api/mess/send'],
    ['relative','//example.invalid/no'], ['credentials','https://user@example.invalid/no']
  ];
  const source = [`[${text}](${url})`,...blocked.map(([label,target])=>`[${label}](${target})`),markdown].join('\n\n');
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.click('Use Cleanroom');
    await openChat(d);
    const s = await show(d,/^guide one/);
    const runs = body(s).slice(0,body(s).findIndex(l=>l.text.startsWith('script')));
    assert.equal(runs.map(l=>l.text).join(''),text);
    assert.ok(new Set(runs.map(l=>l.y)).size>=3,'fixture must exercise distinct lines');
    for (const run of runs) await tap(d,run.text,{expected:link(url)});
    await tap(d,runs.at(-1).text,{double:true,expected:write(text)});
    const originalRoute = await d.fragment();
    for (const [label] of blocked) await tap(d,label==='script' ? /^script/ : label);
    assert.equal(await d.fragment(),originalRoute);
    noMutation(f);
  },{markdown:source,documentProbe:true});
});
// @relation(RF-SYS-TEST-HELM-DOC-010, scope=range_end)

// @relation(RF-SYS-TEST-HELM-DOC-012, scope=range_start, role=Test)
test('mid-document width changes retain a passage and rebuild its hit targets', {timeout:60000}, async()=>{
  const label = i => `long link ${i} with lots of words across the whole page including destination ${i}`;
  const url = i => `https://example.invalid/${i}`;
  const prose = '日本語を読みます。'.repeat(4);
  const source = Array.from({length:50},(_,i)=>`Passage ${i} [${label(i)}](${url(i)}) ${prose}`).join('\n\n');
  await withBrowser(async ({driver:d,fixture:f})=>{
    await openChat(d);
    await d.wheel(9400);
    const id = 29, title = `Passage ${id} `, target = /destination 29$/;
    const before = await show(d,title);
    const y = find(before,title).y;
    const closeToAnchor = s => assert.ok(Math.abs(find(s,title).y-y)<=24,'anchor moved more than a line');
    await d.resize(480);
    const wide = await show(d,title);
    closeToAnchor(wide);
    assert.notEqual(find(wide,target).text,find(before,target).text,'link must actually rewrap');
    await tap(d,target,{double:true,expected:write(`Passage ${id} ${label(id)} ${prose}`)});
    await tap(d,target,{expected:link(url(id))});
    await d.resize(320);
    closeToAnchor(await show(d,title));
    await d.wheel(40000);
    await show(d,'Passage 49 ');
    await d.wheel(-40000);
    await show(d,'Passage 0 ');
    await d.click('Done');
    await d.label(more);
    noMutation(f);
  },{markdown:source,documentProbe:true});
});
// @relation(RF-SYS-TEST-HELM-DOC-012, scope=range_end)

// @relation(RF-SYS-TEST-HELM-DOC-003, scope=range_start, role=Test)
test('a wrapped, collapsed Japanese block copies in full before single-click expansion', {timeout:60000}, async()=>{
  const jp = '「先頭」'+('今日は、日本語の文章です。「東京駅」ＡＢＣ・café、👩‍💻🇯🇵✈️。').repeat(6)+'終端';
  const source = jp.repeat(12);
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(320);
    await d.open('Photos');
    const s = await d.label(more);
    const start = /^「先頭」/;
    assert.ok(body(s).some(l=>l.y>find(s,start).y && /[。、東京]/.test(l.text)));
    await tap(d,start,{double:true,expected:write(source)});
    assert.ok(!done(await d.state()),'copy must not expand the collapsed block');
    await tap(d,start);
    await d.label('Done');
    await d.wheel(400000);
    await show(d,/終端$/);
    noMutation(f);
  },{markdown:source,documentProbe:true});
});
// @relation(RF-SYS-TEST-HELM-DOC-003, scope=range_end)

// @relation(RF-SYS-TEST-HELM-DOC-005, RF-SYS-TEST-HELM-DOC-006, RF-SYS-TEST-HELM-DOC-009, scope=range_start, role=Test)
test('wide code blocks and table pan independently; vertical drag still scrolls prose', {timeout:60000}, async()=>{
  const first = 'FIRST '+ 'abcde '.repeat(11)+'ONE-END';
  const second = 'SECOND '+ 'fghij '.repeat(11)+'TWO-END';
  const table = markdown.slice(markdown.indexOf('| Thing'),markdown.indexOf('Safe bare')).trim();
  const source = ['```\n'+first+'\n```','```\n'+second+'\n```',table,
    ...Array.from({length:20},(_,i)=>'Prose paragraph '+i)].join('\n\n');
  await withBrowser(async ({driver:d,fixture:f})=>{
    await openChat(d);
    const initial = await show(d,'Thing');
    assert.ok(!visible(initial,/ONE-END$/) && !visible(initial,/TWO-END$/) && !visible(initial,'Reach me'));
    const x = (s,p) => find(s,p).x;
    const pan = async (p,target) => {
      const y = find(await d.state(),p).y+12;
      for (let i=0;i<3;i++) await d.drag(266,y,-220,0);
      return show(d,target);
    };
    const a = await pan(/^FIRST/,/ONE-END$/);
    assert.ok(x(a,/^FIRST/)<x(initial,/^FIRST/));
    assert.equal(x(a,/^SECOND/),x(initial,/^SECOND/));
    assert.deepEqual(find(a,'Prose paragraph 0'),find(initial,'Prose paragraph 0'));
    const b = await pan(/^SECOND/,/TWO-END$/);
    assert.equal(x(b,/^FIRST/),x(a,/^FIRST/));
    assert.ok(x(b,/^SECOND/)<x(a,/^SECOND/));
    const c = await pan('Thing','Reach me');
    assert.ok(visible(c,'Last') && visible(c,'Status'));
    assert.equal(x(c,/^FIRST/),x(b,/^FIRST/));
    assert.equal(x(c,/^SECOND/),x(b,/^SECOND/));
    assert.equal(c.width,320);
    assert.deepEqual(find(c,'Prose paragraph 0'),find(initial,'Prose paragraph 0'));
    assert.deepEqual(await d.documentCalls(),[],'drag must not copy or activate links');
    await tap(d,/ONE-END$/,{double:true,expected:write(first)});
    await tap(d,'Reach me',{double:true,expected:write(copy[3].text)});
    await d.drag(...point(visible(c,'Reach me')),0,-158);
    // A fast flick can carry paragraph zero entirely above the visible body.
    await d.wait(s=>{
      const first=find(s,/^Prose paragraph /);
      return first && (first.text!=='Prose paragraph 0' || first.y<find(c,'Prose paragraph 0').y);
    },'vertical drag over table scrolls prose');
    assert.deepEqual(await d.documentCalls(),[...write(first),...write(copy[3].text)]);
    await d.resize(960);
    await d.wheel(-40000);
    const desktop = await show(d,'Reach me');
    assert.equal(desktop.width,960);
    assert.ok(visible(desktop,'Last'));
    noMutation(f);
  },{markdown:source,documentProbe:true});
});
// @relation(RF-SYS-TEST-HELM-DOC-005, RF-SYS-TEST-HELM-DOC-006, RF-SYS-TEST-HELM-DOC-009, scope=range_end)

function articlePeer(doc,{projection={}, media, stale=false}={}) {
  const cursor = 'aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:1';
  const source = 'a'.repeat(64);
  const {offset,nextOffset,markdown,...document} = doc;
  const item = {type:'item',id:'b'.repeat(64),source,ref:'c'.repeat(64),
    title:'Shared article',summary:'Summary',author:'Author',url:'',kind:'full',
    read:true,published:0,received:9000,...projection};
  const rows = [
    {type:'source',id:source,title:'Reference feed',folders:[],active:true,failed:false,success:1},
    // The unversioned rec.item lookup returns only metadata, not this descriptor.
    {...item,document}
  ];
  return {callModule(_role,method,q) {
    if (method==='rec.sync') return {result:{cursor,snapshot:q.cursor!==cursor,reset:false,more:false,rows:q.cursor===cursor?[]:rows}};
    if (method==='rec.bodies') return {result:{bodies:[{ref:item.ref,document:doc}]}};
    if (method==='rec.item') return {result:{...item,ref:stale?'d'.repeat(64):item.ref}};
    if (method==='rec.media' && media) return media;
    return {status:404};
  }};
}

test('REC root badge follows a confirmed collection mark, not a cancelled one', {timeout:60000}, async()=>{
  const peer=articlePeer(reading(markdown),{projection:{read:false}}), writes=[];
  const rec={callModule(role,method,q) {
    if (method!=='rec.read') return peer.callModule(role,method,q);
    writes.push(q);
    return {result:{operationId:q.operationId,id:q.scope,read:q.read,accepted:true,
      cursor:'aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:2'}};
  }};
  await withBrowser(async ({driver:d})=>{
    await d.resize(320);
    await d.click('REC');
    const root=await d.label('1');
    assert.ok(match(root,'News').x<match(root,'1').x);
    assert.ok(!match(root,'History') && !match(root,'Downloads') && match(root,'Storage'));
    await d.click('News'); await d.click('All');
    await d.click('Mark All Read'); await d.label('Mark 1 article read?');
    await d.click('Cancel');
    assert.deepEqual(writes,[]);
    await d.click('Mark All Read'); await d.click('Mark Read');
    await d.wait(()=>writes.length===1,'one collection receipt');
    assert.equal(writes[0].scope,'news-all'); assert.equal(writes[0].read,true);
    await d.click('< Back'); await d.click('< Back');
    await d.wait(s=>match(s,'Storage') && !match(s,'1'),'zero badge hidden');
  },{rec,documentProbe:true});
});

// @relation(RF-SYS-TEST-DOC-001, RF-SYS-TEST-HELM-DOC-008, scope=range_start, role=Test)
for (const [module,path,handled] of [
  ['Mail',['MESS','Mailboxes','Test & Mail','Inbox','Test letter'],e=>e.kind==='mess.mail' && e.action==='read' &&
    e.q.account==='Test & Mail' && e.q.mailbox==='in+box' && e.q.id==='a/b'],
  ['REC',['REC','News','All','Shared article'],e=>e.kind==='rec.bodies'],
  ['FLOOR',['FLOOR','Managed Sessions','Fixture FLOOR'],e=>e.kind==='floor.sessionOperation' && e.op==='detail' && e.tier==='2']
]) test(`${module} reads and copies the canonical reference through NOC`, {timeout:60000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.click('Use Cleanroom');
    await d.resize(320);
    for (const name of path) await d.click(name);
    if (module==='FLOOR') {
      await d.click(/Read More/);
      await d.label('Done');
    }
    assert.equal((await show(d,'Heading one')).width,320);
    assert.ok(f.events.some(handled),`expected ${module} request through NOC`);
    await tap(d,'Heading one',{double:true,expected:write('Heading one')});
    await d.wheel(40000);
    await show(d,'End of example.');
    await f.offline();
    await d.wheel(-40000);
    await show(d,'Heading one');
    await d.click(module==='FLOOR' ? 'Done' : '< Back');
    if (module!=='FLOOR') {
      await d.click(path.at(-1));
      await show(d,'Heading one');
      await d.wheel(40000);
      await show(d,'End of example.');
    } else await d.label(/Read More/);
    noMutation(f);
  },{markdown,rec:module==='REC' ? articlePeer(reading(markdown)) : undefined,documentProbe:true});
});
// @relation(RF-SYS-TEST-DOC-001, RF-SYS-TEST-HELM-DOC-008, scope=range_end)

// @relation(RF-SYS-TEST-HELM-DOC-011, RF-SYS-TEST-REC-DOC-002, scope=range_start, role=Test)
for (const mode of ['authorized REC','stale REC ref','REC token in Mail','REC token in FLOOR'])
  test(`document image authorization: ${mode}`, {timeout:60000}, async()=>{
    const {exchanges:{rec}} = JSON.parse(await readFile(fixtureFile('wire'),'utf8'));
    const {document} = rec.result.bodies[0], {projection} = rec;
    const rgb = [191,41,231];
    const gate = Promise.withResolvers();
    const peer = articlePeer(document,{projection,stale:mode==='stale REC ref',
      media:gate.promise.then(()=>({result:{mime:'image/png',data:solidPng(rgb).toString('base64')}}))});
    const lookups = f => f.events.filter(e=>e.kind==='rec.item');
    const fetches = f => f.events.filter(e=>e.kind==='rec.media');
    try {
      await withBrowser(async ({driver:d,fixture:f})=>{
        try {
          await d.resize(320);
          if (mode==='REC token in Mail') {
            for (const name of ['MESS','Mailboxes','Test & Mail','Inbox','Test letter']) await d.click(name);
          } else if (mode==='REC token in FLOOR') {
            await d.click('FLOOR'); await d.click('Managed Sessions');
            await d.click('Fixture FLOOR');
          } else {
            await d.click('REC');
            await d.click('News');
            await d.click('All');
            await d.click(projection.title);
          }
          await d.label('Tea');
          await d.label('Cup');
          assert.equal(await d.count(rgb),0,'no decoded image before delivery');
          if (mode==='authorized REC') {
            await d.wait(()=>fetches(f).length>0,'scoped rec.media lookup');
            const media=fetches(f);
            const itemLookup=lookups(f).find(e=>e.input.id===rec.media.id);
            assert.ok(itemLookup && f.events.indexOf(itemLookup)<f.events.indexOf(media[0]),
              'NOC checks the current article before requesting its image');
            assert.deepEqual(media.map(({input:q})=>[q.id,q.ref,q.asset]),[[rec.media.id,rec.media.ref,rec.media.asset]]);
            gate.resolve();
            await d.wait(async s=>(await d.count(rgb))>=200*s.ratio*s.ratio,'decoded fixture image painted');
          } else {
            if (mode==='stale REC ref') {
              await d.wait(()=>lookups(f).some(e=>e.input.id===rec.media.id),'lookup of the article with a changed ref');
            } else await d.wait(()=>f.events.some(e=>e.kind==='rec.sync'),'REC present alongside the foreign body');
            // If dispatch were incorrectly allowed, return real PNG bytes
            // for the negative cases too, and check both peer and pixels.
            gate.resolve();
            await delay(800);
            await d.label('Cup');
            assert.equal(await d.count(rgb),0);
            assert.deepEqual(fetches(f),[],'must refuse before contacting the media peer');
            if (mode!=='stale REC ref') assert.deepEqual(lookups(f),[],'foreign text must not look up a REC item');
          }
        } finally { gate.resolve(); }
      },{markdown:document.markdown,rec:peer});
    } finally { gate.resolve(); }
  });
// @relation(RF-SYS-TEST-HELM-DOC-011, RF-SYS-TEST-REC-DOC-002, scope=range_end)

const {recipes,pageLimit,maxDocumentBytes} = JSON.parse(await readFile(fixtureFile('transfer'),'utf8'));
const materialize = r => (r.prefix ?? '') +
  (r.prefixRepeat?.unit.repeat(r.prefixRepeat.count) ?? '') +
  (r.repeatAscii?.unit.repeat(r.repeatAscii.count) ?? '') +
  (r.separator ?? '') + (r.tail ?? '').repeat(r.repeatTail ?? 1);
const requests = f => f.events.filter(e=>e.kind==='mess.event').map(e=>e.input);
const pages = f => [...new Map(f.events.filter(e=>e.kind==='document-page').map(e=>[e.offset,e])).values()];
const small = async d => {
  await d.click('< Back');
  await d.click('Archive');
  await d.label(/^Reading row/);
};
function expectPages(f, markdown, offsets) {
  const received = pages(f), revision = reading(markdown).revision;
  assert.deepEqual(received.map(e=>e.offset),offsets);
  assert.deepEqual(received.map(e=>e.end),offsets.slice(1).concat(Buffer.byteLength(markdown)));
  assert.ok(requests(f).length>=offsets.length-1 && offsets.length>1);
  for (const q of requests(f)) {
    assert.deepEqual([q.id,q.event,q.format,q.revision],['!photos:fixture.test','$entry-52','doc-v1',revision]);
    assert.ok(offsets.slice(1).includes(Number(q.offset)),`unexpected continuation offset ${q.offset}`);
  }
}

// @relation(RF-SYS-TEST-DOC-007, scope=range_start, role=Test)
test('a Unicode split resumes after a failed continuation, without reselection', {timeout:60000}, async()=>{
  const recipe = recipes.find(r=>r.id==='split-and-resume'), markdown = materialize(recipe);
  const boundary = recipe.expect.firstNextOffset;
  const peer = {markdown,dropContinuation:true};
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(320);
    await d.open('Photos');
    const interrupted = await d.wait(()=>requests(f).some(q=>Number(q.offset)===boundary),'attempted dropped continuation');
    assert.ok(!match(interrupted,more) && !match(interrupted,/^a{5}/),'partial document must not become readable');
    assert.deepEqual(pages(f).map(e=>e.offset),[0]);
    peer.dropContinuation = false;
    await expand(d);
    await d.wheel(150000000);
    const tail = await d.label('Link');
    for (const p of ['Anchor','茶','500','*literal*']) assert.ok(match(tail,p),p);
    const offsets = [0];
    for (let offset=boundary; offset<Buffer.byteLength(markdown); offset+=pageLimit) offsets.push(offset);
    expectPages(f,markdown,offsets);
    assert.equal(pages(f)[1].first,recipe.expect.firstCharacterOfSecondPage);
    await d.click('Done');
    await small(d);
  },{chatDocument:peer});
});
// @relation(RF-SYS-TEST-DOC-007, scope=range_end)

// @relation(RF-SYS-TEST-DOC-007, RF-SYS-TEST-HELM-DOC-013, scope=range_start, role=Test)
for (const [id,expected] of [['boundary-exact','ready'],['boundary-over','oversized'],['limit-nesting','unavailable']])
  test(`document limit ${id} is ${expected}; Archive still opens`, {timeout:60000}, async()=>{
    const recipe = recipes.find(r=>r.id===id), markdown = materialize(recipe);
    await withBrowser(async ({driver:d,fixture:f})=>{
      await d.resize(320);
      await d.open('Photos');
      if (expected==='oversized') {
        assert.equal(Buffer.byteLength(markdown),maxDocumentBytes+1);
        const s = await d.label('Body too large');
        assert.ok(!match(s,more));
        assert.deepEqual(requests(f),[]);
      } else {
        await expand(d);
        if (expected==='unavailable') await d.label('Document unavailable');
        else {
          assert.equal(Buffer.byteLength(markdown),maxDocumentBytes);
          const head = await show(d,/^x{2,}$/);
          const columns = visible(head,/^x{2,}$/).text.length;
          const finalRun = 'x'.repeat(markdown.length%columns || columns);
          await d.wheel(150000000);
          await d.wait(s=>body(s).filter(l=>/^x+$/.test(l.text)).at(-1)?.text===finalRun,
            'final run at the reader tail');
          expectPages(f,markdown,Array.from({length:recipe.expect.pageCount},(_,i)=>i*pageLimit));
        }
        await d.click('Done');
      }
      await small(d);
      assert.ok(!f.events.some(e=>e.kind==='send' || e.kind==='effect'));
    },{chatDocument:{markdown}});
  });
// @relation(RF-SYS-TEST-DOC-007, RF-SYS-TEST-HELM-DOC-013, scope=range_end)

// @relation(RF-SYS-TEST-HELM-DOC-007, scope=range_start, role=Test)
test('repeated Archive entries retain the selected anchor while history backfills', {timeout:90000}, async()=>{
  const count = recipes.find(r=>r.id==='long-timeline').rowCount;
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(320);
    await d.open('Archive');
    await show(d,`Row ${count-1}`);
    await d.wheel(-2100);
    const selected = `Row ${count-6}`;
    const before = await show(d,selected);
    const row = visible(before,selected);
    const readMore = body(before).find(l=>l.y>row.y && more.test(l.text));
    assert.ok(readMore && readMore.y<row.y+220,'selected entry exposes its own Read more');
    await d.at(...point(readMore));
    await d.label('Done');
    await show(d,selected);
    const offsets = () => new Set(f.events.filter(e=>e.kind==='history' && e.id===f.archive).map(e=>e.offset));
    const openedDuring = offsets().size;
    await d.wait(()=>offsets().size>openedDuring,'an earlier history page requested while the sheet is open');
    assert.ok(done(await d.state()));
    await d.click('Done');
    const after = await show(d,selected);
    assert.equal(visible(after,selected).y,row.y,'same logical row, not an equal opening or absolute offset');
    const wanted = Array.from({length:Math.ceil(count/30)},(_,i)=>i*30);
    await d.wait(()=>offsets().has(wanted.at(-1)),'oldest Archive page requested',50000);
    assert.deepEqual([...offsets()].sort((a,b)=>a-b),wanted);
    await d.wheel(-10000000);
    await show(d,'Row 0');
    await d.wheel(10000000);
    await show(d,`Row ${count-1}`);
    noMutation(f);
  },{archiveRows:count});
});
// @relation(RF-SYS-TEST-HELM-DOC-007, scope=range_end)
