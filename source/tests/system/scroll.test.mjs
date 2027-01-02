import assert from 'node:assert/strict';
import test from 'node:test';
import {withBrowser} from './browser.mjs';

// All rows cross the ordinary connected NOC API; no client database injection.
function library() {
  const id=i=>i.toString(16).padStart(64,'0');
  const epoch='aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:1';
  const rows=Array.from({length:140},(_,i)=>({type:'source',id:id(i+1),title:`Feed ${String(i).padStart(3,'0')}`,
    active:true,failed:false,success:1,folders:[]}));
  for (let i=0;i<360;i++) rows.push({type:'item',id:id(i+1000),source:id(1+i%140),ref:id(800+i),read:i%2===0,
    document:{profile:'rf-md-1',state:'unavailable'},title:`Article ${i}`,summary:`Summary ${i}`,author:'Author',url:'',kind:'link',published:0,received:9000-Math.floor(i/3)});
  return {callModule(role,method,q) {
    if (method!=='rec.sync') return {status:503};
    const first=q.cursor===epoch ? rows.length : Number(q.cursor?.split(':')[2]??0);
    const more=first+100<rows.length;
    return {result:{cursor:more ? `${epoch}:${first+100}` : epoch,snapshot:first<rows.length,
      reset:false,more,rows:rows.slice(first,first+100)}};
  }};
}

async function scroll(d,name,pattern) {
  const start=await d.wait(s=>s.labels.some(l=>pattern.test(l.text)),`${name} list`);
  const p=start.panes.at(-1);
  const series=[];
  for (const direction of [1,-1]) {
    await d.raw({x:100,y:p.top+60,wheel:direction*100,frames:86});
    let samples;
    await d.wait(async()=>{
      samples=await d.read(`JSON.parse(document.querySelector('#helm-aim').dataset.samples || '[]')`);
      return samples.length>0;
    },`${name} wheel burst`);
    assert.ok(samples.length>=60,`${name}: only ${samples.length} frames`);
    if (name==='REC articles') await d.label(direction>0 ? 'Article 70' : 'Article 1');
    if (name==='Chats') await d.label(direction>0 ? 'Room 70' : 'Room 1');
    series.push(...samples.map((s,i)=>({...s,interval:i?s.time-samples[i-1].time:0})));
  }
  const sum=key=>series.reduce((n,s)=>n+s[key],0);
  function percentile(key,p) {
    const a=series.map(s=>s[key]).filter(Boolean).sort((a,b)=>a-b);
    return +a[Math.ceil(a.length*p)-1]?.toFixed(2);
  }
  const distance=Math.max(...series.map(s=>s.pos));
  console.log(name,{frames:series.length,distance,prepare:sum('prepare'),draw:sum('draw'),misses:sum('misses'),
    work95:percentile('work',.95),interval95:percentile('interval',.95),interval99:percentile('interval',.99)});
  assert.ok(distance>60*60 && series.at(-1).pos<120,`${name}: cross a window and return`);
  assert.ok(series.every(s=>s.rows>0),`${name}: blank frame`);
  assert.equal(sum('draw'),0,'SQL in draw');
  assert.equal(sum('prepare'),0,'UI SQL during list scrolling');
}

// @relation(RF-SWT-HELM-011, scope=line, role=Test)
for (const name of ['Chats','REC sources','REC articles','Mail','FLOOR']) {
  test(`connected scrolling: ${name}`,{timeout:50000},async()=>{
    await withBrowser(async({driver:d})=>{
      await d.resize(320);
      if (name.startsWith('REC')) {
        await d.click('REC'); await d.click('News'); await d.label('Feed 000');
        if (name==='REC articles') await d.click('All');
        await scroll(d,name,name==='REC sources' ? /^Feed / : /^Article /);
        if (name==='REC articles') {
          await d.click('< Back'); await d.click('Unread');
          const unread=await d.label('Article 1');
          assert.ok(!unread.labels.some(l=>l.text==='Article 0'),'old scope leaked into Unread');
        }
      } else if (name==='FLOOR') {
        await d.click(name); await d.click('Managed Sessions'); await scroll(d,name,/^Session /);
      } else {
        await d.click('MESS'); await d.click(name==='Mail' ? 'Mailboxes' : 'All Chats');
        if (name==='Mail') { await d.click('Test & Mail'); await d.click('Inbox'); }
        await scroll(d,name,name==='Mail' ? /^Letter / : /^Room /);
      }
    },name.startsWith('REC') ? {rec:library()} : {scrollRows:90});
  });
}
