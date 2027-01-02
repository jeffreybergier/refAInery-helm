// Assertions concern presented state and independent fixture observations. Never
// call C actions, poke the application database or locate controls by private IDs.
import assert from 'node:assert/strict';
import { oneEffect } from './evidence.mjs';
import { checkDocumentTheme, themeFixture } from './document-theme.mjs';

export const scenarios = [];
const add = (id,title,requirements,run,options) => scenarios.push({id,title,requirements,run,options});
const mess = (n,...args) => add('HELM-MESS-'+String(n).padStart(3,'0'),...args);
const text = ['RF-SYS-061','RF-SW-HELM-005'];
const draft = ['RF-SYS-HELM-001','RF-SW-HELM-016'];
const delivery = ['RF-SYS-063','RF-SW-HELM-017'];
const rich = ['RF-SYS-061','RF-SW-HELM-013'];
const room = 'Fixture MESS', line = 'Fixture LINE';
async function checkSync(d, expected) {
  await d.click('Sync Status');
  await d.label(expected);
  await d.click('Done');
  await d.wait(s=>!has(s,'Sync Status'),'dismiss sync dialog');
}
const pane = s => s.panes.find(p=>p.screen===s.leaf);
const matches = (l,re) => typeof re === 'string' ? l.text === re : re.test(l.text);
const labels = (s,re) => s.labels.filter(l=>l.screen===s.leaf && matches(l,re));
const has = (s,re) => labels(s,re).length > 0;
const control = (s,re) => s.controls.findLast(l=>l.screen===s.leaf && matches(l,re));
const sends = f => f.events.filter(e=>e.kind==='send');
const compose = async (d,value) => { await d.edit(); return d.fill(value); };
const submit = async (d,value) => { await compose(d,value); await d.press('Control+Enter'); };
const settled = (d, value) => d.wait(s=>has(s,value) && has(s,'SENT') && !s.editor,'outgoing text and SENT',21000);
const back = async d => { await d.click('< Back'); await d.wait(s=>s.leaf===2 && s.title==='All Chats','back to list'); };

// @relation(RF-SYST-HELM-001, RF-SWT-HELM-001, scope=range_start, role=Test)
mess(1,'Compose in the selected room',text,async ({driver:d,fixture:f})=>{
  await d.open(room);
  const s = await compose(d,'Hello HELM');
  assert.equal(s.title,room);
  assert.ok(!control(s,'Send').disabled);
  assert.equal(sends(f).length,0);
});
mess(2,'Return inserts a newline without sending',text,async ({driver:d,fixture:f})=>{
  await d.open(room); await compose(d,'First'); await d.press('Enter'); await d.press('x');
  await d.wait(s=>s.editor?.value==='First\nx','newline followed by text');
  assert.equal(sends(f).length,0);
});
mess(3,'Command+Return submits one exact message',text,async ({driver:d,fixture:f})=>{
  await d.open(room); const value='Hello 🌍'; await compose(d,value); await d.press('Meta+Enter');
  await settled(d,value); assert.equal(oneEffect(f.events,value).room,f.room);
});
for (const cancel of [false,true]) mess(cancel?5:4, `Synthetic IME ${cancel?'cancel':'commit'}`,draft,async ({driver:d,fixture:f,capture})=>{
  await d.open(room); await compose(d,'雪');
  await d.raw({ime:'start',value:'雪にほん'});
  await d.wait(s=>s.editor?.value==='雪にほん' && control(s,'Send').disabled,'preedit blocks send');
  await d.press('Control+Enter');
  assert.equal(sends(f).length,0); await capture('preedit');
  const value=cancel?'雪':'雪日本';
  await d.raw({ime:'end',value});
  await d.wait(s=>s.editor?.value===value && !control(s,'Send').disabled,'composition settled');
  await d.reload(); await d.open(room); assert.equal((await d.edit()).editor.value,value);
  assert.equal(sends(f).length,0);
});
mess(6,'Select and replace native text without touching the host clipboard',text,async ({driver:d})=>{
  await d.open(room); await compose(d,'Hello雪'); await d.press('Shift+ArrowLeft');
  await d.wait(s=>s.editor?.selection==='雪','selection'); await d.press('x');
  await d.wait(s=>s.editor?.value==='Hellox','replacement');
});
mess(7,'Independent drafts survive room switches',draft,async ({driver:d})=>{
  await d.open(room); await compose(d,'First draft'); await back(d);
  await d.click(line); await d.label('Write a message'); await compose(d,'Second draft'); await back(d);
  await d.click(room); await d.label('First draft'); assert.equal((await d.edit()).editor.value,'First draft');
  await back(d); await d.click(line); await d.label('Second draft');
});
mess(8,'Restore an unsent multiline draft after full reload',draft,async ({driver:d,fixture:f,capture})=>{
  const value='こんにちは\nHello 😆'; await d.open(room); await compose(d,value); await capture('draft');
  await d.reload(); await d.open(room); assert.equal((await d.edit()).editor.value,value);
  assert.equal(sends(f).length,0);
});
mess(9,'Long native draft scrolls within its field',text,async ({driver:d})=>{
  await d.open(room); await compose(d,'one\ntwo\nthree\nfour\nfive');
  const {editor:e,height} = await d.wait(s=>s.editor?.scrollable,'textarea overflow');
  assert.ok(e.y+e.h <= height); await d.press('Control+Home'); await d.press('Shift+ArrowRight');
  await d.wait(s=>s.editor?.selection==='o','navigate to first character');
});
mess(10,'Enforce the UTF-8 byte limit without splitting a character',draft,async ({driver:d})=>{
  const value='雪'.repeat(1000); await d.open(room); await compose(d,value); await d.press('x');
  await d.wait(s=>s.editor?.value===value && has(s,'Draft full'),'reject byte 3001');
});
// @relation(RF-SYST-HELM-001, RF-SWT-HELM-001, scope=range_end)

// @relation(RF-SYST-HELM-002, RF-SWT-HELM-002, scope=range_start, role=Test)
mess(11,'Click Send and clear the accepted draft',delivery,async ({driver:d,fixture:f})=>{
  const value='First delivery'; await d.open(room); await compose(d,value); await d.click('Send');
  await settled(d,value); assert.equal(oneEffect(f.events,value).room,f.room);
  assert.equal((await d.edit()).editor.value,'');
});
async function pair(d,f) {
  await d.wait(s=>labels(s,'SENT').length===2 && has(s,'First') && has(s,'Second'),'both accepted',24000);
  const ops = ['First','Second'].map(v=>oneEffect(f.events,v).op);
  assert.deepEqual(f.events.filter(e=>e.kind==='effect').map(e=>e.op),ops);
}
mess(12,'Sequential sends preserve order',delivery,async ({driver:d,fixture:f})=>{
  await d.open(room); await submit(d,'First'); await submit(d,'Second'); await pair(d,f);
});
for (const retry of [false,true]) mess(retry?14:13,retry?'Retry checks the original operation':'Permanent rejection remains visible',delivery,
  async ({driver:d,fixture:f,capture})=>{
    await d.open(room); await submit(d,'!fail synthetic'); await d.label('Failed · Retry');
    const op = sends(f)[0].op;
    if (retry) {
      await capture('before-retry'); await d.click('Failed · Retry');
      await d.wait(s=>f.events.some(e=>e.kind==='lookup' && e.op===op) && has(s,'Failed · Retry'),'terminal receipt after retry');
    }
    assert.equal(sends(f).length,1);
    assert.deepEqual(f.events.filter(e=>e.kind==='reject').map(e=>e.op),[op]);
    assert.ok(!f.events.some(e=>e.kind==='effect'));
    await d.click('< Back');
    await d.label('OUTBOX · FAILED');
  });
for (const reconnect of [false,true]) mess(reconnect?16:15,reconnect?'Reconnect and drain the queue in order':'Queue while disconnected',delivery,
  async ({driver:d,fixture:f,capture})=>{
    await d.open(room); await d.label('Refused attachment'); await f.offline(); await checkSync(d,'Offline');
    await submit(d,'First'); await d.wait(s=>has(s,'First') && has(s,/QUEUED|OUTCOME UNKNOWN/),'offline bubble');
    if (reconnect) await submit(d,'Second');
    await capture('offline'); assert.equal(sends(f).length,0);
    if (reconnect) {
      await f.online(); await pair(d,f); await checkSync(d,'Mail sync paused');
    }
  });
for (const reload of [false,true]) mess(reload?18:17,reload?'Reload with a send in flight':'Recover a lost acknowledgement',delivery,
  async ({driver:d,fixture:f,capture})=>{
    f.state.slowAck = true;
    await d.open(room); const value='Lost acknowledgement'; await submit(d,value);
    await d.wait(s=>has(s,value) && !s.editor && f.events.some(e=>e.kind==='effect'),'outgoing bubble and provider effect before reply');
    assert.ok(!f.events.some(e=>e.kind==='lookup'));
    await capture('sending');
    if (reload) { await d.reload(); await d.open(room); }
    else { await d.wait(s=>has(s,'Status unknown'),'the 30-second send deadline',40000); await capture('unknown'); }
    await d.wait(s=>has(s,value) && f.events.some(e=>e.kind==='lookup'),'outgoing bubble and receipt lookup');
    await checkSync(d,'Empty');
    oneEffect(f.events,value,true);
  });
mess(19,'Retire the outbox bubble only after an exact history echo',[...delivery,'RF-SYS-064'],async ({driver:d,fixture:f,capture})=>{
  const value='Echo me'; await d.open(room); await submit(d,value); await settled(d,value);
  const {op} = oneEffect(f.events,value); await capture('accepted'); f.echo(op);
  await d.wait(s=>f.events.some(e=>e.kind==='echo') && labels(s,value).length===1 && !has(s,'SENT'),'one history row replaces local bubble');
  oneEffect(f.events,value);
});
// @relation(RF-SYST-HELM-002, RF-SWT-HELM-002, scope=range_end)

// @relation(RF-SYST-HELM-003, RF-SWT-HELM-003, scope=line, role=Test)
mess(20,'Read-only history cannot send',['RF-SYS-060','RF-SW-HELM-005'],async ({driver:d,fixture:f})=>{
  await d.open('Archive'); await d.label(/^Read only/); await d.press('Tab'); await d.press('Control+Enter');
  const s=await d.state(); assert.ok(!s.editor && !control(s,'Send') && !control(s,'PACKS'));
  assert.equal(sends(f).length,0);
});

const red=[196,48,43], green=[56,160,76], blue=[43,108,196], gold=[232,186,44];
async function painted(d,rgb,area,box) {
  return d.wait(async s=>(await d.count(rgb,box)) >= area*s.ratio*s.ratio, `painted RGB ${rgb}, area >= ${area}`);
}
const sticker = async d => {
  await d.click('PACKS'); await d.label(/^Fixture Hearts/); await d.click('Import');
  await d.wait(s=>!has(s,'Import') && control(s,'Heart'),'private import reflected in picker'); await d.click('Heart');
  await d.label(/^Sticker attached/); await d.click('Send'); await d.label('SENT');
};
const packRequest = e => e.kind==='mess.packs' && e.action==='media' && e.asset==='emoji_grin';

// @relation(RF-SYST-HELM-004, RF-SWT-HELM-004, scope=range_start, role=Test)
mess(21,'Retina density and full-color face pixels',text,async ({driver:d})=>{
  await d.open(line); const value='😆😆😆'; await submit(d,value);
  const s=await settled(d,value), label=labels(s,value)[0];
  assert.equal(label.pixels,Math.round(label.size*s.ratio));
  assert.ok(Math.abs(s.ratio-s.dpr)<0.03);
  const ink=await d.emojiInk(label);
  assert.ok(ink.yellow>100*s.ratio*s.ratio && ink.dark>5 && ink.top>0 && ink.bottom<ink.height-1,JSON.stringify(ink));
});
mess(22,'Received sticker occupies an aspect-fit image region',text,async ({driver:d})=>{
  await d.open('Photos'); await d.label(/Read more/); await d.wheel(-4000); await d.label('A photo');
  // The photo is taller than half the compact pane. Bring the sticker
  // below it into view before applying the unchanged pixel threshold.
  await d.wheel(360); await painted(d,red,12000);
});
mess(23,'Received inline assets keep their order and fallback',text,async ({driver:d,fixture:f})=>{
  await d.open(room); const s=await d.label('❤');
  // Canonical text parts paint without the source's trailing separator space.
  for (const [word,rgb] of [['check',red],['cool',blue]]) {
    const l=labels(s,word)[0]; assert.ok(l,word);
    await painted(d,rgb,210,{x:l.x-25,y:l.y,w:25,h:l.h});
  }
  const before=labels(s,'break')[0]; assert.ok(before,'break');
  await painted(d,green,210,{x:before.x+before.w-6,y:before.y,w:32,h:before.h});
  const parts = new Set(f.events.filter(e=>e.kind==='mess.media' && e.event==='$helm-multi').map(e=>Number(e.part)));
  assert.deepEqual([...parts].sort((a,b)=>a-b),[1,3,7],'the fallback at part 5 must not request artwork');
});
// @relation(RF-SYST-HELM-004, RF-SWT-HELM-004, scope=range_end)

// @relation(RF-SYST-HELM-005, RF-SWT-HELM-005, scope=range_start, role=Test)
for (const reload of [false,true]) mess(reload?26:24,reload?'Restore outgoing artwork after reload':'Standalone sticker preserves an unrelated draft',rich,
  async ({driver:d,fixture:f,capture})=>{
    await d.open(line); if (!reload) await compose(d,'Keep me');
    f.state.slowCatalog=!reload;
    await sticker(d); await painted(d,red,12000);
    if (reload) { await capture('sent'); await d.reload(); await d.open(line); await d.label('SENT'); await painted(d,red,12000); }
    else assert.equal((await d.edit()).editor.value,'Keep me');
    const send=oneEffect(f.events,''); assert.equal(send.room,f.lineRoom);
    assert.deepEqual(send.artwork,[{pack:'sticker-42',asset:'sticker_heart'}]);
  });
mess(25,'Insert a pack emoji between mixed-script text at a UTF-16 boundary',rich,async ({driver:d,fixture:f})=>{
  await d.open(line); await compose(d,'雪🎉'); await d.click('PACKS'); await d.click('Emoji'); await d.click('Grin');
  if (!(await d.state()).editor) await d.edit();
  await d.wait(s=>s.editor?.value==='雪🎉◆','inline binding');
  await d.press('Control+End'); await d.press('x'); await d.press('Control+Enter'); await d.label('SENT');
  const send=oneEffect(f.events,'雪🎉x');
  assert.deepEqual(send.artwork,[{pack:'emoji-helmtest',asset:'emoji_grin',at:3}]);
  const s=await d.label('雪🎉'), left=labels(s,'雪🎉')[0], right=labels(s,'x')[0];
  assert.ok(right.x>left.x+23 && right.y===left.y);
  await painted(d,green,250,{x:right.x-24,y:right.y,w:24,h:right.h});
});
for (const offline of [false,true]) mess(offline?28:27,offline?'Open prefetched pack offline after a cold reload':'Prefetch owned artwork before selecting a room',rich,
  async ({driver:d,fixture:f})=>{
    await d.wait(s=>s.leaf===0 && f.events.some(packRequest),'unselected owned media request',24000);
    assert.ok(!f.events.some(e=>e.kind==='mess.packs' && e.action==='media' && e.pack==='sticker-42'));
    if (offline) {
      await d.reload(); await d.open(line); await d.label(/^A cached message/);
      await f.offline(); await checkSync(d,'Offline');
    } else await d.open(line);
    await d.click('PACKS'); await d.click('Emoji'); await d.label(/^Fixture Emoji/); await painted(d,green,500);
    assert.equal(f.events.filter(packRequest).length,1);
  });
mess(50,'Send a pack emoji alone in iMessage without consuming text',rich,async ({driver:d,fixture:f})=>{
  await d.open('Fixture iMessage'); await compose(d,'Keep me');
  await d.click('PACKS'); await d.click('Emoji'); await painted(d,green,500); await d.click('Grin');
  assert.ok(!f.events.some(e=>e.kind==='send'));
  await d.click('Send'); await d.label('SENT');
  const send=oneEffect(f.events,'');
  assert.equal(send.room,'!helm-imessage:fixture.test');
  assert.deepEqual(send.artwork,[{pack:'emoji-helmtest',asset:'emoji_grin'}]);
  assert.equal((await d.edit()).editor.value,'Keep me');
},{autoPacks:true});
mess(49,'Sync both LINE pack types from Home and use them offline',rich,async ({driver:d,fixture:f})=>{
  const media = (pack, asset) => f.events.filter(e=>e.kind==='mess.packs' && e.action==='media' && e.pack===pack && e.asset===asset);
  await d.wait(s=>s.leaf===0 && media('sticker-42','sticker_heart').length && media('emoji-helmtest','emoji_grin').length,
    'both account pack types prefetch without opening a chat',24000);
  const scope = media('emoji-helmtest','emoji_grin')[0].id;
  assert.match(scope,/^line-[a-f0-9]{64}$/);
  assert.equal(media('sticker-42','sticker_heart')[0].id,scope);
  await d.open(line); await d.label(/^A cached message/);
  await f.offline(); await checkSync(d,'Offline');
  await d.click('PACKS'); await d.label(/^Fixture Hearts/); await painted(d,red,500);
  assert.ok(!has(await d.state(),'Import'));
  await d.click('Emoji'); await d.label(/^Fixture Emoji/); await painted(d,green,500);
  assert.ok(!has(await d.state(),'Packs unavailable'));
  assert.equal(media('sticker-42','sticker_heart').length,1);
  assert.equal(media('emoji-helmtest','emoji_grin').length,1);
  assert.ok(!f.events.some(e=>e.kind==='mess.packs' && e.action==='import'));
},{autoPacks:true});
// @relation(RF-SYST-HELM-005, RF-SWT-HELM-005, scope=range_end)

// @relation(RF-SYST-HELM-006, RF-SWT-HELM-006, scope=range_start, role=Test)
mess(30,'Restore the LINE destination without retargeting sends',['RF-SYS-059','RF-SW-HELM-015'],async ({driver:d,fixture:f})=>{
  await d.click('MESS'); await d.click('LINE');
  const filtered=s=>has(s,line) && !has(s,room) && !has(s,'Archive');
  await d.wait(filtered,'only LINE'); assert.equal(await d.fragment(),'#/mess/line');
  await d.reload('#/mess/line'); await d.wait(filtered,'restored LINE');
  await d.click(line); await d.label('Write a message'); await submit(d,'Filtered'); await settled(d,'Filtered');
  assert.equal(oneEffect(f.events,'Filtered').room,f.lineRoom);
});
const reading=['RF-SYS-064','RF-SW-HELM-005'];
async function scrollBack(d) {
  await d.open('Archive'); const latest=await d.label('Reading row 31');
  await d.wheel(-840);
  return d.wait(s=>pane(s).pos>0 && pane(s).pos<pane(latest).pos && !has(s,'Reading row 31'),'earlier history');
}
const anchor=s=>labels(s,/^Reading row/).find(l=>l.y>=pane(s).top);
const preserved=(s,l)=>labels(s,l.text).some(a=>a.y===l.y);
mess(31,'Open at newest and scroll to oldest',reading,async ({driver:d})=>{
  await d.open('Archive'); const s=await d.label('Reading row 31'); assert.ok(pane(s).pos>0);
  await d.wheel(-4000); await d.wait(s=>pane(s).pos===0 && has(s,'Reading row 00'),'oldest entry');
});
mess(32,'Restore a reading anchor after reload',reading,async ({driver:d,capture})=>{
  const l=anchor(await scrollBack(d)); await capture('anchor'); await back(d); await d.reload(); await d.open('Archive');
  await d.wait(s=>preserved(s,l),'same row at same height');
});
mess(33,'Do not jump on arrival while reading history',reading,async ({driver:d,fixture:f,capture})=>{
  const l=anchor(await scrollBack(d)); await capture('anchor'); f.append();
  await d.wait(s=>f.events.some(e=>e.kind==='history' && e.count===33) && preserved(s,l),'new page requested with stable anchor');
  await d.label(/^Read only/); await capture('after-arrival'); assert.ok(preserved(await d.state(),l));
  await d.wheel(4000); await d.label('New arrival 32');
});
mess(34,'Follow arrivals at the bottom',reading,async ({driver:d,fixture:f})=>{
  await d.open('Archive'); const s=await d.label('Reading row 31'); f.append();
  await d.wait(t=>has(t,'New arrival 32') && pane(t).pos>pane(s).pos,'follow newest');
});
mess(35,'Quote, inspect both replies and restore parent position',['RF-SYS-059','RF-SW-HELM-011','RF-SW-HELM-014'],async ({driver:d,capture})=>{
  await d.open(room); await d.label('Refused attachment'); await d.wheel(-4000);
  const before=await d.label('MESS message'); await d.click('MESS message'); await d.click('Quote');
  const quote=await d.label('REPLIES 2'); assert.ok(has(quote,'QUOTED MESSAGE') && labels(quote,'The quoted root message').length===2);
  await capture('quote'); await d.click('REPLIES 2'); await d.label(/^First thread/); await d.wheel(-4000);
  await d.wait(s=>has(s,/^First thread/) && has(s,/^Second thread/) && !control(s,'Send'),'two distinct replies');
  await capture('thread'); await d.click('< Back'); await d.wait(s=>has(s,'MESS message') && pane(s).pos===pane(before).pos,'parent position');
});
// @relation(RF-SYST-HELM-006, RF-SWT-HELM-006, scope=range_end)
// @relation(RF-SYST-HELM-008, scope=range_start, role=Test)
mess(41,'Restore a message from browser history and open an uncached event',['RF-SYS-HELM-003','RF-SW-HELM-018'],async ({driver:d,fixture:f})=>{
  const chat='#/mess/chats/~IWhlbG06Zml4dHVyZS50ZXN0';
  const clickAtTop = async text => {
    const chatVisible = s=>s.title===room && s.leaf===3 && pane(s) && !has(s,'Done');
    const before = await d.wait(chatVisible,'conversation ready to scroll');
    if (pane(before).pos!==0) await d.wheel(-4000);
    // The step acknowledges dispatch, not paint. If we moved, require a new
    // presented frame at the top before reading the target's hit geometry.
    const s = await d.wait(s=>chatVisible(s) && pane(s).pos===0 &&
      (pane(before).pos===0 || s.frame>before.frame), 'presented conversation at top');
    const hit = labels(s,text).find(l=>l.y+l.h/2>=pane(s).top &&
      l.y+l.h/2<pane(s).top+pane(s).height);
    assert.ok(hit,`${text} must be visible inside the conversation`);
    await d.at(hit.x+hit.w/2,hit.y+hit.h/2);
  };
  await d.open(room); await d.label('Refused attachment');
  await clickAtTop('MESS message'); await d.label('Done');
  assert.equal(await d.fragment(),chat+'/~JGhlbG0tdGVzdA');
  await d.read('(history.back(),true)');
  await d.wait(s=>s.title===room && !has(s,'Done'),'back to conversation');
  await d.read('(history.forward(),true)'); await d.label('Done');
  await d.click('Done'); await d.wait(s=>!has(s,'Done') && s.title===room,'close selected message');
  await clickAtTop('The quoted root message'); await d.label('Done');
  assert.equal(await d.fragment(),chat+'/~JGhlbG0tcm9vdA');
  await d.fresh(chat+'/~JG91dHNpZGU',async other=>{
    await other.label('Outside the history window'); await other.label('Done');
    assert.equal(await other.fragment(),chat+'/~JG91dHNpZGU');
  });
  await d.follow(chat+'/~JG91dHNpZGU');
  await d.follow('#/floor'); await d.label('Managed Sessions');
  await d.wait(s=>s.title==='FLOOR' && !has(s,'Done'),'superseding navigation wins');
  await d.follow('#/mess/chats/%00');
  await d.label('Link unavailable');
  assert.equal(sends(f).length,0);
});
mess(42,'Share a mail placement without percent escapes',['RF-SYS-HELM-003','RF-SW-HELM-018'],async ({driver:d})=>{
  await d.click('MESS'); await d.click('Mailboxes'); await d.click('Test & Mail');
  await d.click('Inbox'); await d.click('Test letter'); await d.label('Hello mail');
  const link=await d.fragment();
  assert.equal(link,'#/mess/mail/~VGVzdCAmIE1haWw/~aW4rYm94/~YS9i');
  await d.fresh(link,async other=>{
    await other.label('Hello mail'); assert.equal(await other.fragment(),link);
    await other.click('< Back'); await other.label('Test letter');
    assert.equal(await other.fragment(),link.slice(0,link.lastIndexOf('/')));
    await other.follow((await other.fragment())+'/mismatch');
    await other.label('Link unavailable');
  });
});
add('HELM-FLOOR-008','Share a managed job and source transcript card',['RF-SYS-HELM-003','RF-SW-HELM-018'],async ({driver:d})=>{
  await transcript(d);
  const job=await d.fragment();
  assert.equal(job,'#/floor/jobs/request-sdl?scope=managed');
  await d.click('A cached FLOOR transcript'); await d.label('Done');
  const card=await d.fragment();
  assert.equal(card,`#/floor/entries/${'1'.repeat(64)}/2/~MTowMDAwMDA?scope=managed`);
  await d.fresh(card,async other=>{
    await other.label('Done'); await other.label('A cached FLOOR transcript');
    assert.equal(await other.fragment(),card);
    await other.follow(job); await other.wait(s=>has(s,'A cached FLOOR transcript') && !has(s,'Done'),'job restored');
    assert.equal(await other.fragment(),job);
    await other.follow('#/floor'); await other.label('Managed Sessions');
    await other.follow('#/floor/runs/run-sdl'); await other.label('A cached FLOOR transcript');
    assert.equal(await other.fragment(),'#/floor/runs/run-sdl?scope=all');
    await other.press('Escape'); await other.label('Fixture FLOOR');
    assert.equal(await other.fragment(),'#/floor?scope=all');
  });
});
add('HELM-FLOOR-009','Keep a queued job link when its session appears',['RF-SYS-HELM-003','RF-SW-HELM-018'],async ({driver:d,fixture:f})=>{
  f.state.queuedLink=true;
  await d.click('FLOOR'); await d.click('In Progress'); await d.click('Queued fixture');
  await d.wait(s=>s.leaf===3,'queued job opened');
  const link=await d.fragment();
  assert.equal(link,'#/floor/jobs/request-sdl?scope=progress');
  f.state.queuedLink=false;
  await d.label('A cached FLOOR transcript');
  assert.equal(await d.fragment(),link);
});
mess(43,'Restore a thread reply and reject missing events',['RF-SYS-HELM-003','RF-SW-HELM-018'],async ({driver:d})=>{
  const roomPath='~IWhlbG06Zml4dHVyZS50ZXN0';
  const thread=`#/mess/threads/${roomPath}/~JGhlbG0tcm9vdA`;
  await d.follow(thread+'/~JGhlbG0tcmVwbHktb25l');
  await d.label('Done'); await d.label('First thread reply under the root');
  await d.click('Done');
  await d.wait(s=>has(s,'First thread reply under the root') && !has(s,'Done') && !control(s,'Send'),'read-only thread restored');
  assert.equal(await d.fragment(),thread);
  // A Matrix event can also be present in the main room history.
  await d.follow(`#/mess/chats/${roomPath}/~JGhlbG0tcmVwbHktb25l`);
  await d.label('Done');
  assert.equal(await d.fragment(),thread+'/~JGhlbG0tcmVwbHktb25l');
  await d.follow(`#/mess/chats/${roomPath}/~JG1pc3Npbmc`);
  await d.label('Link unavailable');
});
// @relation(RF-SYST-HELM-008, scope=range_end)
// @relation(RF-SYST-HELM-006, RF-SWT-HELM-006, scope=range_start, role=Test)
mess(36,'Aggregate reactions beside their message',['RF-SYS-062','RF-SW-HELM-012'],async ({driver:d})=>{
  await d.open(room); await d.label('Refused attachment'); await d.wheel(-4000);
  const s=await d.label(/👍×2 🎉/); const tag=labels(s,/👍×2 🎉/)[0];
  assert.ok(tag.y>labels(s,'MESS message')[0].y && tag.y<labels(s,'Refused attachment')[0].y);
});
mess(37,'Scroll through an oversized Unicode body',reading,async ({driver:d,capture})=>{
  await d.open('Photos'); await d.click(/Read more/);
  const first=await d.label('Done'); assert.ok(!control(first,'Next')); await capture('first-page');
  await d.wheel(40000);
  await d.wait(s=>labels(s,/END$/).length===1 && pane(s).pos===pane(first).pos,'end of reader without scrolling chat');
  await capture('last-page'); await d.click('Done'); await d.wait(s=>!control(s,'Done'),'reader dismissed');
});
mess(38,'Expand an image and dismiss it',text,async ({driver:d,capture})=>{
  await d.open('Photos'); await d.label(/Read more/); await d.wheel(-4000);
  const photo=labels(await d.label('A photo'),'A photo')[0];
  await painted(d,gold,12000); await d.at(photo.x+15,photo.y-75); await d.wait(s=>s.photo,'expanded');
  await painted(d,gold,60000); await capture('fullscreen'); await d.at(185,285); await d.wait(s=>!s.photo && has(s,'A photo'),'dismissed');
});
mess(39,'Refused media retains message text',text,async ({driver:d,fixture:f})=>{
  await d.open(room); await d.wait(s=>has(s,'Image unavailable') && has(s,'Refused attachment') && f.events.some(e=>e.event==='$helm-denied'),'refused media fallback');
});
mess(40,'Synthetic wheel shows then fades its scrollbar',reading,async ({driver:d,capture})=>{
  await d.open('Archive'); await d.label('Reading row 31'); await d.wheel(-120);
  const s=await d.wait(s=>pane(s).bar>0,'visible scrollbar'); await capture('scroll');
  await d.wait(t=>!pane(t).bar && pane(t).pos===pane(s).pos,'faded without movement');
});
// @relation(RF-SYST-HELM-006, RF-SWT-HELM-006, scope=range_end)

// @relation(RF-SYST-HELM-007, RF-SWT-HELM-007, scope=range_start, role=Test)
const list=['RF-SYS-091','RF-SW-HELM-009'];
const detail=['RF-SYS-090','RF-SW-HELM-003'];
async function floor(d) { await d.click('FLOOR'); await d.click('Managed Sessions'); return d.label('Fixture FLOOR'); }
async function transcript(d) { await floor(d); await d.click('Fixture FLOOR'); return d.label('A cached FLOOR transcript'); }
add('HELM-FLOOR-001','Select scope and sort, then toggle unread',list,async ({driver:d,capture})=>{
  await d.click('FLOOR');
  const menu=await d.label('In Progress');
  assert.ok(has(menu,'Managed Sessions') && has(menu,'Pi Sessions') && has(menu,'All Sessions'));
  await capture('scope');
  await d.click('Managed Sessions');
  const s=await d.label('Fixture FLOOR'); assert.ok(!has(s,'Goals') && !has(s,'Standalone Pi'));
  const bar=['Mark All Read','View','Find','New Goal'].map(name=>control(s,name));
  assert.ok(bar.every((c,i)=>c && c.h===44 && c.y===s.height-48 && (!i || c.x>=bar[i-1].x+bar[i-1].w)));
  assert.ok(bar.slice(2).every(c=>c.w===44));
  await d.click('View');
  const view=await d.label('Unread Only');
  assert.ok(control(view,'Newest First').selected && control(view,'All').selected);
  assert.ok(!control(view,'Oldest First').selected && !control(view,'Unread Only').selected);
  await d.click('Fixture FLOOR');
  await d.wait(s=>!has(s,'Oldest First') && has(s,'View'),'outside tap dismisses without opening row');
  await d.click('View'); await d.click('Oldest First');
  await d.wait(s=>!has(s,'Oldest First') && has(s,'View'),'oldest selected');
  await d.click('< Back'); await d.click('Pi Sessions');
  const pi=await d.label('Standalone Pi'); assert.ok(!has(pi,'Fixture FLOOR'));
  await d.click('< Back'); await d.click('All Sessions');
  await d.click('View'); await d.click('Oldest First');
  const all=await d.wait(s=>has(s,'Fixture FLOOR') && has(s,'Standalone Pi') && !has(s,'Newest First'),'both scopes');
  assert.ok(labels(all,'Fixture FLOOR')[0].y < labels(all,'Standalone Pi')[0].y);
  await d.click('View'); await d.click('Newest First');
  const newest=await d.wait(s=>has(s,'View') && !has(s,'Oldest First'),'newest selected');
  assert.ok(labels(newest,'Standalone Pi')[0].y < labels(newest,'Fixture FLOOR')[0].y);
  await d.click('View'); await d.click('Unread Only');
  await d.wait(s=>control(s,'View')?.selected && has(s,'Fixture FLOOR') && !has(s,'Standalone Pi'),'exclude read session');
  await capture('unread');
  await d.click('View'); await d.click('All'); await d.label('Standalone Pi'); await d.click('< Back'); await d.click('Managed Sessions');
  const goals=await d.label('Fixture FLOOR');
  assert.ok(has(goals,'View') && has(goals,'Fixture FLOOR') && !has(goals,'Standalone Pi'));
});
add('HELM-FLOOR-002','Search and clear the managed list',list,async ({driver:d})=>{
  await floor(d); await d.click('Find');
  await d.wait(s=>s.editor?.focused && s.editor.type==='text','native single-line Find');
  await d.raw({ime:'start',value:'ゆき'});
  await d.wait(s=>s.editor?.value==='ゆき' && has(s,'Fixture FLOOR'),'preedit leaves results alone');
  await d.raw({ime:'end',value:'雪'}); await d.label('No matching sessions');
  await d.press('Control+a'); await d.press('f');
  await d.wait(s=>s.editor?.value==='f' && has(s,'Fixture FLOOR'),'replace selected query');
  await d.press('Backspace'); await d.wait(s=>s.editor?.value==='' && has(s,'Fixture FLOOR'),'clear query');
  await d.click('Done'); await d.wait(s=>!s.editor && control(s,'Find'),'dismiss native search');
});
add('HELM-FLOOR-007','Restore a multiline goal and submit from the list',list,async ({driver:d,fixture:f,capture})=>{
  await floor(d); await d.click('New Goal');
  const s=await d.wait(s=>has(s,'Local') && has(s,'Submit Goal'),'new goal dialog');
  assert.ok(control(s,'Submit Goal').disabled && has(s,'User Initiated') && has(s,'Unlimited'));
  const draft='Synthetic goal\n'+'plain text line\n'.repeat(220)+'雪'.repeat(5);
  assert.equal(Buffer.byteLength(draft),3550);
  await d.click('Describe a new goal…'); await d.fill(draft);
  await d.click('Done'); await d.click('Local');
  const menu=await d.wait(s=>has(s,'Planner'),'eligible agents');
  assert.ok(!has(menu,'Worker only'));
  await d.click('Planner'); await d.label('Medium');
  await d.click('High'); await d.click('Max');
  await d.click('Medium'); await d.click('Off');
  await d.click('Planner'); await d.click('Local');
  await d.wait(s=>has(s,'High') && !has(s,'Off') && !has(s,'Max'),'unreachable workers hidden');
  await d.click('Local'); await d.click('Planner');
  await d.wait(s=>has(s,'Max') && has(s,'Off'),'role settings restored');
  await d.click('User Initiated'); await d.click('Background');
  await d.click('Unlimited'); await d.click('4 hours');
  await capture('goal'); await d.click('Cancel'); await d.click('Find'); await d.fill('z');
  await d.press('Control+Enter'); await d.label('No matching sessions');
  assert.ok(!f.events.some(e=>e.kind==='floor.submit'));
  await d.click('Done');
  await d.label('Fixture FLOOR'); await d.reload(); await floor(d); await d.resize(375); await d.click('New Goal');
  await d.wait(s=>has(s,'Planner') && has(s,'Background') && has(s,'4 hours') && has(s,'Max') && has(s,'Off'),'restored settings');
  await capture('narrow-goal'); await d.edit();
  await d.wait(s=>s.editor?.value===draft,'goal restored independently of search');
  await d.click('Submit Goal');
  await d.wait(s=>!s.editor && has(s,'Fixture FLOOR') && control(s,'New Goal') &&
    f.events.some(e=>e.kind==='floor.submit'),'submitted without leaving list');
  assert.deepEqual(f.events.filter(e=>e.kind==='floor.submit').map(e=>[e.goal,e.root,e.priority,e.timeBound,e.thinkingLevels]),
    [[draft,'other','background','4h',{other:'max',worker:'off'}]]);
  await d.click('New Goal');
  await d.wait(s=>has(s,'Local') && has(s,'User Initiated') && has(s,'Unlimited') &&
    has(s,'Describe a new goal…') && control(s,'Submit Goal')?.disabled,'fresh defaults after send');
});
add('HELM-FLOOR-003','Reach transcript and composer at narrow width',['RF-SYS-041','RF-SW-HELM-007'],async ({driver:d})=>{
  await d.resize(375); const s=await transcript(d);
  assert.ok(control(s,'Timeline').y + control(s,'Timeline').h <= control(s,'Send').y);
  for (const t of ['1 Goal','2 Chat','3 Activity','4 Thinking','Timeline','Root 001','Stats','Oldest First','Write a Reply','Send']) {
    const c=control(s,t); assert.ok(c && c.x>=0 && c.x+c.w<=375 && c.y+c.h<=s.height,t);
  }
});
add('HELM-FLOOR-004','Request Thinking and reverse the order',detail,async ({driver:d,fixture:f,capture})=>{
  await transcript(d); await d.click('4 Thinking');
  await d.wait(s=>has(s,'4 Thinking') && f.events.some(e=>e.op==='detail' && e.key===f.session && e.tier==='4'),'tier 4 fetched');
  await d.click('Oldest First'); const menu=await d.label('Newest First'); await capture('actions');
  assert.ok(control(menu,'Oldest First').selected && !control(menu,'Newest First').selected);
  const dismiss=control(menu,'Dismiss');
  assert.equal(dismiss.y+dismiss.h,menu.height-12);
  for (const name of ['Oldest First','Newest First','Mark as Read','Dismiss']) {
    const button=control(menu,name), label=menu.labels.findLast(l=>l.screen===menu.leaf && l.text===name);
    assert.ok(button && label && button.h===46 && Math.abs(label.x+label.w/2-button.x-button.w/2)<=2,name);
  }
  await d.click('Newest First'); await d.wait(s=>!control(s,'Oldest First') && control(s,'Newest First'),'newest selected');
  await d.click('Newest First'); assert.ok(control(await d.label('Oldest First'),'Newest First').selected);
  await d.click('Dismiss'); await d.wait(s=>!control(s,'Oldest First') && control(s,'Newest First'),'dismiss preserves order');
  await d.click('Newest First'); await d.click('Oldest First');
  await d.wait(s=>control(s,'Oldest First') && !control(s,'Newest First'),'oldest restored');
});
add('HELM-FLOOR-005','Read usage without sending a command',['RF-SYS-090','RF-SW-HELM-010'],async ({driver:d,fixture:f,capture})=>{
  await transcript(d); await d.click('Stats'); const stats=await d.label('Records: 42');
  assert.ok(has(stats,'5s') && has(stats,'Cost: Not Recorded'));
  await capture('stats'); await d.click('Done'); await d.wait(s=>!has(s,'SESSION STATISTICS'),'stats dismissed');
  assert.deepEqual(f.events.filter(e=>e.op && e.op!=='detail').map(e=>e.op),['statistics']);
});
add('HELM-FLOOR-006','Queue a managed reply only to the selected synthetic session',detail,async ({driver:d,fixture:f})=>{
  await transcript(d); await d.click('Write a Reply'); await d.fill('Synthetic reply'); await d.click('Send');
  await d.wait(s=>!s.editor && f.events.some(e=>e.op==='reply'),'reply reaches synthetic FLOOR');
  const actions=f.events.filter(e=>e.op && e.op!=='detail'); assert.equal(actions.length,1);
  assert.equal(actions[0].key,f.session); assert.equal(actions[0].message,'Synthetic reply');
});
// @relation(RF-SYST-HELM-007, RF-SWT-HELM-007, scope=range_end)

// @relation(RF-SYS-TEST-HELM-DOC-002, scope=range_start, role=Test)
add('HELM-UI-001','Flow and paint mixed document styles in both themes at both widths',
  ['RF-SYS-HELM-DOC-002','RF-SW-HELM-DOC-002'],checkDocumentTheme,themeFixture);
// @relation(RF-SYS-TEST-HELM-DOC-002, scope=range_end)
