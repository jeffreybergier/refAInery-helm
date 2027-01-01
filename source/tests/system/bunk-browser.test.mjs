import assert from 'node:assert/strict';
import test from 'node:test';
import { mkdir, writeFile } from 'node:fs/promises';
import { join } from 'node:path';
import { match, withBrowser } from './browser.mjs';
import { root } from './services.mjs';

const output = join(root,'build/system-tests','bunk-'+Date.now());
const id = n => n.toString(16).padStart(64,'0');
const card = '#/bunk/contacts/'+id(3);
const event = n => '#/bunk/occurrences/'+id(n);
const pane = s => s.panes.find(p=>p.screen===s.leaf);
const firstAddress = '1 Sample Lane';
const secondAddress = '2 Example Walk\n架空町 二丁目';

const plusDays=(day,n)=>new Date(Date.parse(day)+n*86400000).toISOString().slice(0,10);

function rows(day, addresses) {
  const end = new Date(Date.parse(day)+86400000).toISOString().slice(0,10);
  return [
    {type:'book',id:id(1),name:'Test book'},
    {type:'calendar',id:id(2),name:'Test calendar',color:'#0077cc'},
    {type:'contact',id:id(3),parent:id(1),name:'Akira Test',sort:'Akira',mine:true,
      fields:[{label:'Name',value:'Akira Test'},{label:'Notes',value:'雪 · Card only'},
        ...(addresses ? [firstAddress,secondAddress].map(value=>({label:'Address',value})) : [])]},
    ...Array.from({length:24},(_,i)=>({
      type:'contact',id:id(10+i),parent:id(1),mine:false,
      name:'Reader '+i,sort:'Reader '+String(i).padStart(2,'0'),
      fields:[{label:'Notes',value:'Replica note '+i}]
    })),
    {type:'occurrence',id:id(6),parent:id(2),title:'Later workshop',start:plusDays(day,3),
      end:plusDays(day,4),location:'Studio',allDay:true,recurring:false,
      fields:[{label:'Title',value:'Later workshop'}]},
    ...[4,5].map(n=>({type:'occurrence',id:id(n),parent:id(2),title:'Workshop '+n,
      start:day,end,location:'Hall '+n,allDay:true,recurring:true,
      fields:[{label:'Title',value:'Workshop '+n},{label:'Description',value:'Session only '+n},
        {label:'Start',value:day},{label:'End',value:end}]}))
  ];
}

function scenario(name,run,{documentProbe=false, revokes=false} = {}) {
  test(name,async t=>{
    const dir = join(output,name);
    await mkdir(dir,{recursive:true});
    t.diagnostic(dir);
    let day;
    await withBrowser(async ({driver:d,fixture:f})=>{
      async function capture(tag) {
        const {state,png}=await d.capture();
        const fragment=await d.fragment();
        await writeFile(join(dir,tag+'.png'),png);
        await writeFile(join(dir,tag+'.json'),JSON.stringify({...state,fragment},null,2));
        return state;
      }
      async function check(tag,fragment,...labels) {
        await d.wait(s=>labels.every(l=>match(s,l)),tag);
        const state=await capture(tag);
        for (const l of labels) assert.ok(match(state,l),tag+': '+l);
        assert.equal(await d.fragment(),fragment,tag);
        return state;
      }
      try {
        await d.wait(()=>f.events.some(e=>e.kind==='bunk' && e.status===200 && e.scoped),
          'cache-scoped BUNK sync before navigation');
        await run({d,f,check,day,dir});
        const revocation = f.events.findIndex(e=>e.kind==='bunk-pat-revoked');
        assert.equal(revocation!==-1,revokes);
        for (const [i,e] of f.events.entries()) {
          const afterRevocation = revocation!==-1 && i>revocation;
          if (e.kind==='bunk')
            assert.deepEqual([e.method,e.status,e.scoped],['GET',afterRevocation ? 401 : 200,true]);
          // A resource-level attachment refusal is not session loss.
          if (e.kind==='denied' && !(afterRevocation && e.status===401))
            assert.deepEqual([e.path,e.status],['/api/mess/media',403]);
        }
      } catch (err) {
        await capture('failure').catch(()=>{});
        throw err;
      } finally {
        const events=f.events.filter(e=>['online','offline','bunk','denied','bunk-pat-revoked'].includes(e.kind));
        await writeFile(join(dir,'trace.json'),JSON.stringify({events,checks:d.log},null,2));
      }
    },{documentProbe,bunk:async ({zone})=>{
      day=new Intl.DateTimeFormat('sv-SE',{timeZone:zone}).format(new Date());
      return rows(day,documentProbe);
    }});
  });
}

// @relation(RF-SWT-BUNK-UI, scope=range_start, role=Test)
// @relation(RF-SYST-BUNK-001, RF-SYST-BUNK-002, RF-SYST-BUNK-SYNC-004, RF-SYST-BUNK-CALENDAR-004, scope=range_start, role=Test)
for (const width of [390,1320]) scenario('readers-'+width,async ({d,f,check,day})=>{
  await d.resize(width);
  async function enter(tag) {
    const home=await check(tag+'-home','#/','HELM','BUNK');
    assert.equal(home.width,width);
    assert.equal(home.labels.filter(l=>l.text==='BUNK').length,1);
    // Side-by-side room layout: hit the miniature, not the text at left.
    const room=pane(home);
    await d.at(room.x+room.width/2+42,match(home,'BUNK').y+22);
    await menu(tag+'-menu');
  }
  async function menu(tag) {
    const s=await check(tag,'#/bunk','Contacts','Calendar');
    const items=s.labels.filter(l=>l.screen===s.leaf && l.y>=pane(s).top);
    assert.deepEqual(items.map(l=>l.text),['Contacts','Calendar']);
    assert.ok(items[0].y+items[0].h<=items[1].y);
  }
  const back=()=>d.click(/^(< Back|Close list|Close detail)$/);
  await enter('first');
  await d.click('Contacts');
  await check('synced','#/bunk/contacts','My Card','Akira Test');
  await d.wait(()=>f.events.some(e=>e.kind==='denied' && e.path==='/api/mess/media' && e.status===403),
    'synthetic MESS attachment refused');
  await f.offline();
  // The worker can still be awaiting a request when the listener goes away.
  // Allow that poll to fail before checking offline navigation and calendar dots.
  await d.click('Sync Status');
  await d.wait(s=>match(s,'Offline'),'offline sync poll',75000);
  await d.click('Done');
  await d.wait(s=>!match(s,'Sync Status'),'dismiss sync dialog');
  const offline=await check('offline','#/bunk/contacts','Akira Test');
  assert.ok(!match(offline,/Offline|Stale|Cached/));
  await d.wheel(4000);
  const list=await check('scrolled','#/bunk/contacts','Reader 23');
  assert.ok(pane(list).pos>0);
  const last=match(list,'Reader 23');
  assert.ok(last.y+last.h<=pane(list).top+pane(list).height);
  await d.click('Reader 23');
  await check('card','#/bunk/contacts/'+id(33),'Reader 23','Replica note 23','Copy');
  await back();
  const restored=await check('contacts-back','#/bunk/contacts','Reader 23');
  assert.equal(pane(restored).pos,pane(list).pos);
  await back();
  await menu('contacts-menu');
  await back();
  await enter('again');
  await d.click('Calendar');
  const agenda='#/bunk/calendar/'+day;
  const calendar=await check('calendar',agenda,'Today',new RegExp(day),'Workshop 4');
  const dates=calendar.controls.filter(c=>c.screen===calendar.leaf && /^\d+$/.test(c.text));
  assert.ok([28,35,42].includes(dates.length));
  const grid={x:pane(calendar).x,y:94,w:pane(calendar).width,h:pane(calendar).top-94};
  const dots=()=>d.count([0,119,204],grid);
  assert.ok(await dots()>0);
  await d.click('Workshop 4');
  await check('occurrence',event(4),'Workshop 4','Session only 4',day);
  await back();
  await check('calendar-back',agenda,'Workshop 4',new RegExp(day));
  await d.click('Calendars');
  await d.click('Hide All');
  await d.click('Done');
  const hidden=await check('hidden',agenda,'All calendars hidden');
  assert.ok(!match(hidden,/Workshop/));
  assert.equal(await dots(),0);
  await d.click('Calendars');
  await d.click('Show All');
  await d.click('Done');
  await check('shown',agenda,'Workshop 4');
  assert.ok(await dots()>0);
  await back();
  await menu('calendar-menu');
});
// @relation(RF-SYST-BUNK-001, RF-SYST-BUNK-002, RF-SYST-BUNK-SYNC-004, RF-SYST-BUNK-CALENDAR-004, scope=range_end)

// @relation(RF-SYST-BUNK-002, scope=range_start, role=Test)
scenario('continuous-agenda',async ({d,check,day})=>{
  await d.resize(320,548);
  const route=date=>'#/bunk/calendar/'+date;
  await d.follow(route(day));
  const start=await check('today',route(day),new RegExp(day),'Workshop 4','Later workshop');
  assert.ok(pane(start).height>=230);
  const dates=start.controls.filter(c=>c.screen===start.leaf && /^\d+$/.test(c.text));
  const first=dates.findIndex(c=>c.text==='1');
  const offset=Number(day.slice(-2))===1 ? 1 : -1;
  const empty=dates[first+Number(day.slice(-2))-1+offset];
  await d.at(empty.x+empty.w/2,empty.y+empty.h/2);
  const selected=plusDays(day,offset);
  await check('empty',route(selected),new RegExp(selected),'No events','Later workshop');
  await d.wheel(4000);
  const next=plusDays(day,3);
  const later=await check('later',route(next),new RegExp(next),'Later workshop');
  assert.ok(pane(later).pos>0 && !match(later,'No events'));
  await d.click('Today');
  const back=await check('return',route(day),new RegExp(day),'Workshop 4');
  assert.equal(pane(back).pos,0);
});

scenario('links',async ({d,check})=>{
  await d.follow(card);
  await check('explicit-card',card,'雪 · Card only');
  await d.reload(card);
  await check('reload-card',card,'雪 · Card only');
  await d.follow(event(4));
  await check('first',event(4),'Session only 4');
  await d.reload(event(4));
  await check('reload-first',event(4),'Session only 4');
  await d.follow(event(5));
  await check('second',event(5),'Session only 5');
  await d.read('(history.back(),true)');
  await check('back',event(4),'Session only 4');
  await d.read('(history.forward(),true)');
  await check('forward',event(5),'Session only 5');
  // Full document navigation, not just another hash change.
  await d.reload(event(5));
  await check('reload',event(5),'Session only 5');
  await d.follow(event(9));
  const missing=await check('missing',event(9),'Event no longer available');
  assert.ok(!missing.labels.some(l=>l.text.startsWith('Session only')));
});
// @relation(RF-SYST-BUNK-002, scope=range_end)

// @relation(RF-SYST-BUNK-003, scope=range_start, role=Test)
scenario('revoked-open-card',async ({d,f,check,dir})=>{
  const note = '雪 · Card only';
  const visibility = () => d.read(`(() => {
    const canvas = document.querySelector('#canvas');
    return {hidden:canvas.hidden, onScreen:canvas.getClientRects().length>0,
      status:document.querySelector('#status').textContent,
      signIn:document.querySelector('#sign-in').getClientRects().length>0,
      text:document.body.innerText, editor:!!document.querySelector('.ime')};
  })()`);
  await d.follow(card);
  await check('open-before-revoke',card,'Akira Test',note);
  assert.equal((await visibility()).onScreen,true,'card must be visible at revocation');
  const beforeRevocation = f.events.length;
  await f.revokeBunkPat();
  await d.wait(()=>f.events.slice(beforeRevocation).some(e=>e.kind==='denied' && e.status===401),
    'NOC rejects a browser request after the PAT is revoked');
  const denied = 'Your NOC session is no longer authorized.';
  await d.wait(s=>s.status===denied,'browser reports revoked session');
  async function hidden(tag) {
    const view = await visibility();
    assert.deepEqual([view.hidden,view.onScreen,view.status,view.signIn,view.editor],
      [true,false,denied,true,false]);
    assert.doesNotMatch(view.text,/Akira Test|Card only/);
    await writeFile(join(dir,tag+'.json'),JSON.stringify(view,null,2));
  }
  await hidden('revoked');
  await d.follow('#/bunk/contacts');
  await d.follow(card);
  assert.equal(await d.fragment(),card);
  await hidden('same-card-after-revoke');
},{revokes:true});
// @relation(RF-SYST-BUNK-003, scope=range_end)

// @relation(RF-SYST-BUNK-CONTACTS-002, scope=range_start, role=Test)
scenario('copy-second-address',async ({d,f,check,dir})=>{
  await d.follow(card);
  const state = await check('addresses',card,'Akira Test','Address',firstAddress,...secondAddress.split('\n'));
  const labels = text => state.labels.filter(l=>l.screen===state.leaf && l.text===text).sort((a,b)=>a.y-b.y);
  const addresses = labels('Address');
  assert.equal(addresses.length,2);
  const copy = labels('Copy').find(l=>Math.abs(l.y-addresses[1].y)<addresses[1].h/2);
  assert.ok(copy,'second address has its own Copy target');
  assert.deepEqual(await d.documentCalls(),[],'clipboard stub installed; no prior dispatch');
  await f.offline();
  await d.at(copy.x+copy.w/2,copy.y+copy.h/2);
  await check('copied',card,'Copied');
  const calls = await d.documentCalls();
  assert.deepEqual(calls,[['write',secondAddress]]);
  await writeFile(join(dir,'document-calls.json'),JSON.stringify(calls,null,2));
},{documentProbe:true});
// @relation(RF-SYST-BUNK-CONTACTS-002, scope=range_end)

// @relation(RF-SYST-BUNK-001, scope=range_start, role=Test)
scenario('selector-320',async ({d,check})=>{
  await d.resize(320,320);
  for (const [theme,toggle] of [['after-hours','Use Cleanroom'],['cleanroom','Use After Hours']]) {
    await d.wait(s=>match(s,toggle,'controls'),`active ${theme} theme`);
    const home = await check(theme+'-home','#/','HELM','BUNK','Contacts & dates');
    assert.deepEqual([home.width,home.height],[320,320]);
    const labels = home.labels.filter(l=>l.text==='BUNK');
    assert.equal(labels.length,1);
    const [label] = labels;
    assert.ok(label.x>=0 && label.y>=0 && label.x+label.w<=320 && label.y+label.h<=320);
    await d.at(pane(home).x+pane(home).width/2+42,label.y+22);
    const menu = await check(theme+'-menu','#/bunk','Contacts','Calendar');
    assert.deepEqual(menu.labels.filter(l=>l.screen===menu.leaf && l.y>=pane(menu).top).map(l=>l.text),
      ['Contacts','Calendar']);
    if (theme==='after-hours') {
      await d.click('< Back');
      await d.click(toggle);
    }
  }
});
// @relation(RF-SYST-BUNK-001, scope=range_end)
// @relation(RF-SWT-BUNK-UI, scope=range_end)
