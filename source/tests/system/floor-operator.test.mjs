// Opt-in connected WASM tests. Only the disposable NOC fixture receives actions.
import test from 'node:test';
import assert from 'node:assert/strict';
import { withBrowser, match } from './browser.mjs';
import { floorSample } from './floor-sample.mjs';
import { sampleCards, sampleStats } from './sample-cards.mjs';

const enabled = (s,name) => match(s,name,'controls')?.disabled === false;

// @relation(RF-SYST-HELM-008, scope=range_start, role=Test)
test('FLOOR scope survives reload, traversal and a goal leaving In Progress', {timeout:120000},async()=>{
  const floor=floorSample();
  await withBrowser(async ({driver:d})=>{
    for (const [name,scope] of [['Pi Sessions','pi'],['All Sessions','all'],['Managed Sessions','managed'],['In Progress','progress']]) {
      await d.follow('#/floor'); await d.wait(s=>s.leaf===1 && match(s,name),'collection menu');
      await d.click(name); await d.label('Mark All Read');
      const link=await d.fragment();
      assert.equal(link,`#/floor?scope=${scope}`);
      await d.reload(link); await d.wait(s=>s.leaf===2 && match(s,name),`restored ${scope}`);
      if (scope==='pi') {
        await d.click(/^Why is the preview/); await d.wait(s=>s.leaf===3,'Pi transcript');
        const pi=await d.fragment();
        assert.match(pi,/^#\/floor\/sessions\/[a-f0-9]{64}\?scope=pi$/);
        await d.reload(pi); await d.wait(s=>s.leaf===3 && match(s,/^Why is the preview/),'restored Pi transcript');
        await d.press('Escape'); await d.wait(s=>s.leaf===2 && match(s,name),'Pi parent');
        assert.equal(await d.fragment(),link);
      }
    }
    await d.click(/^Restore offline/); await d.label('2 Chat');
    const job=await d.fragment();
    assert.equal(job,'#/floor/jobs/request-demo-0?scope=progress');
    await d.read('(history.back(),true)'); await d.wait(s=>s.leaf===2 && match(s,'In Progress'),'history parent');
    await d.read('(history.forward(),true)'); await d.label('2 Chat');
    assert.equal(await d.fragment(),job);
    // This completed, read goal is no longer in the restored collection.
    const ended='#/floor/jobs/request-demo-2?scope=progress';
    await d.reload(ended); await d.label('2 Chat');
    assert.equal(await d.fragment(),ended);
    await d.press('Escape'); await d.wait(s=>s.leaf===2 && match(s,'In Progress'),'original collection');
    assert.equal(await d.fragment(),'#/floor?scope=progress');
    assert.ok(!match(await d.state(),/^Fix the midnight/));
  },{floor});
});

// @relation(RF-SYST-HELM-008, scope=range_end)

async function openRestore(d) {
  await d.click('FLOOR'); await d.click('Managed Sessions'); await d.click(/^Restore offline/);
}

// @relation(RF-SYST-HELM-010, scope=range_start, role=Test)
test('FLOOR retention: a confirmed Keep Forever change updates the entire conversation', {timeout:90000}, async()=>{
  const sample=floorSample(), calls=[];
  const fixture=sample('floor.sessionSnapshot').result;
  const members=fixture.rows.filter(r=>r.session.managed?.requestId==='request-demo-1');
  const since=Date.now()-86400000;
  const floor=(method,input)=>{
    if (method==='floor.sessionOperation' && input.op==='retention') {
      assert.ok(members.some(r=>r.session.key===input.key));
      calls.push(input.keepForever);
      return {result:{keepForever:input.keepForever}};
    }
    if (method!=='floor.sessionSnapshot') return sample(method,input);
    return {result:{...fixture,rows:fixture.rows.map(r=>!members.includes(r) ? r : {
      revision:`${r.revision}-${calls.length}`,session:{...r.session,keepForever:calls.at(-1)??false,
        expiringSince:calls.length ? null : since,deleteAt:calls.length ? null : since+864000000}})}};
  };
  await withBrowser(async ({driver:d})=>{
    await d.resize(375,640); await d.click('FLOOR'); await d.click('Managed Sessions'); await d.label(/^Expiring /);
    await d.click(/^Choose a retention/); await d.label(/^Expiring /);
    await d.click('Oldest First'); await d.click('Keep Forever');
    await d.wait(s=>calls.length===1 && !match(s,/^Expiring /),'confirmed protection',15000);
    await d.click('Oldest First'); await d.click('Stop Keeping Forever');
    await d.wait(()=>calls.length===2,'confirmed release',15000);
    assert.deepEqual(calls,[true,false]);
  },{floor});
});
// @relation(RF-SYST-HELM-010, scope=range_end)

test('In Progress counts active or unread goals once and drops acknowledged results', {timeout:45000},async()=>{
  const sample=floorSample(), modified=Date.now()-1000;
  let read=false;
  const floor=(method,input)=>{
    if (method==='floor.sessionOperation' && input.op==='read' && !input.key) {
      read=true;
      return {result:{marked:6}};
    }
    if (method!=='floor.sessionSnapshot') return sample(method,input);
    const row=(id,title,run,status,unread,root=true)=>({revision:`${id}-${read}`,session:{
      key:id.repeat(64),title,modified,unread:unread && !read,
      managed:run ? {requestId:`request-${run}`,runId:`run-${run}`,kind:'planner',isRoot:root,agentId:`agent-${id}`,status} : null,
      ...(run && {job:{status}})}});
    return {result:{requests:[],rows:[row('a','Still working','one','running',false),
      row('b','Finished goal','two','completed',false),row('c','Worker A','two','completed',true,false),
      row('d','Worker B','two','completed',true,false),row('e','Read blocker','three','blocked',false),
      row('f','Standalone Pi',null,null,true)]}};
  };
  await withBrowser(async ({driver:d})=>{
    await d.resize(375,640); await d.click('FLOOR');
    const badge=(s,n)=>{
      const title=match(s,'In Progress'), count=match(s,n);
      return title && count && Math.abs(title.y-count.y)<12;
    };
    await d.wait(s=>badge(s,'2'),'active goal plus one unread group');
    await d.click('In Progress');
    const list=await d.label('Finished goal');
    assert.ok(match(list,'Still working') && !match(list,'Read blocker') && !match(list,'Standalone Pi'));
    await d.click('Mark All Read'); await d.click('Mark All Read');
    await d.wait(s=>read && match(s,'Still working') && !match(s,'Finished goal'),'only active goals remain');
    await d.press('Escape'); await d.wait(s=>badge(s,'1'),'progress badge follows read receipts');
    await d.click('Managed Sessions'); await d.label('Finished goal'); await d.label('Read blocker');
  },{floor});
});

test('slow FLOOR receipts serialize two independent goals and a confirmed Mark All Read', {timeout:60000},async()=>{
  const sample=floorSample(), calls=[], modified=Date.now()-1000;
  const rows=['completed','blocked'].map((status,i)=>({revision:'initial',goalRevision:String(i+1).repeat(64),session:{
    key:(i?'b':'a').repeat(64),title:`Receipt ${i}`,modified,unread:false,job:{status},
    managed:{requestId:`request-${i}`,runId:`run-${i}`,kind:'planner',isRoot:true,agentId:'agent-001',status}}}));
  const first=Promise.withResolvers(), bulk=Promise.withResolvers();
  const floor=async(method,input)=>{
    if (method==='floor.sessionSnapshot') return {result:structuredClone({rows,requests:[]})};
    if (method!=='floor.sessionOperation' || !['unread-goal','read'].includes(input.op)) return sample(method,input);
    calls.push(input);
    if (calls.length===1) await first.promise;
    if (input.op==='read') await bulk.promise;
    for (const row of rows) if (!input.key || row.session.key===input.key) {
      row.session.unread=!!input.key; row.revision+='x'; row.goalRevision='d'.repeat(64);
    }
    return {result:{marked:input.key?1:2}};
  };
  await withBrowser(async({driver:d})=>{
    try {
      await d.resize(375,640); await d.click('FLOOR'); await d.click('Managed Sessions');
      await d.click('Completed'); await d.click('Mark as Unread');
      await d.wait(()=>calls.length===1,'first receipt in flight');
      await d.click('Blocked'); await d.click('Mark as Unread');
      await d.click('Mark All Read'); await d.click('Mark All Read');
      assert.equal(calls.length,1);
      first.resolve();
      await d.wait(()=>calls.length===3,'both goals followed by bulk read',20000);
      assert.deepEqual(calls.map(c=>[c.op,c.key]),[['unread-goal',rows[0].session.key],['unread-goal',rows[1].session.key],['read',undefined]]);
      assert.ok(rows.every(r=>r.session.unread));
      bulk.resolve();
      await d.wait(()=>rows.every(r=>!r.session.unread),'bulk receipt applied');
    } finally { first.resolve(); bulk.resolve(); }
  },{floor});
});

test('managed status buttons separate goal actions from navigation and acknowledge only the selected group', {timeout:60000},async()=>{
  const sample=floorSample(), {rows,requests}=sample('floor.sessionSnapshot').result;
  const group=rows.filter(r=>r.session.managed?.requestId==='request-demo-1');
  const root=group.find(r=>r.session.managed.isRoot), reads=[], commands=[];
  for (const r of group) r.goalRevision='a'.repeat(64);
  const floor=(method,input)=>{
    if (method==='floor.steer' || method==='floor.cancel') {
      commands.push({method,...input});
      return {result:{accepted:true}};
    }
    if (method==='floor.sessionOperation' && input.op==='unread-goal') {
      reads.push(input);
      root.session.unread=true;
      for (const r of group) { r.revision+='-unread'; r.goalRevision='c'.repeat(64); }
      return {result:{marked:1}};
    }
    if (method==='floor.sessionOperation' && input.op==='read-goal') {
      reads.push(input);
      for (const r of group) { r.session.unread=false; r.revision+='-read'; r.goalRevision='b'.repeat(64); }
      return {result:{marked:1}};
    }
    if (method==='floor.sessionSnapshot') return {result:structuredClone({rows,requests})};
    return sample(method,input);
  };
  await withBrowser(async({driver:d})=>{
    await d.resize(375,640); await d.click('FLOOR'); await d.click('In Progress');
    await d.label('Blocked'); await d.click('Blocked');
    const actions=await d.label('Mark as Read');
    assert.ok(!match(actions,'Wrap Up','controls') && !match(actions,'Cancel Goal','controls'));
    await d.click('Mark as Read');
    await d.wait(s=>reads.length===1 && !match(s,'Blocked') && match(s,'Running'),'only the acknowledged goal leaves In Progress');
    assert.deepEqual(reads,[{op:'read-goal',key:root.session.key,query:`at=${'a'.repeat(64)}`}]);
    await d.click('Queued');
    const queued=await d.label('Cancel Goal');
    assert.ok(!match(queued,'Mark as Read','controls') && !match(queued,'Wrap Up','controls'));
    await d.click('Dismiss'); await d.click('Running');
    await d.label('Wrap Up'); await d.label('Mark as Read'); await d.click('Cancel Goal');
    await d.label('Keep Running'); await d.click('Keep Running');
    assert.equal(commands.length,0);
    await d.click('Running'); await d.click('Wrap Up');
    await d.wait(()=>commands.length===1,'one wrap up');
    assert.equal(commands[0].kind,'wrap-up'); assert.equal(commands[0].requestId,'request-demo-0');
    await d.click('Queued'); await d.click('Cancel Goal'); await d.label('Keep Running');
    assert.equal(commands.length,1);
    await d.click('Cancel Goal'); await d.wait(()=>commands.length===2,'confirmed cancellation');
    assert.equal(commands[1].method,'floor.cancel'); assert.equal(commands[1].requestId,'request-waiting');
    assert.notEqual(commands[1].operationId,commands[0].operationId);
    await d.press('Escape'); await d.click('Managed Sessions');
    const managed=await d.label('Blocked');
    assert.ok(match(managed,'Blocked','controls'),'read inactive status remains actionable');
    await d.click('Blocked');
    const undo=await d.label('Mark as Unread');
    assert.ok(!match(undo,'Mark as Read','controls') && !match(undo,'Cancel Goal','controls'));
    await d.click('Mark as Unread');
    await d.wait(()=>reads.length===2,'one unread operation');
    assert.deepEqual(reads[1],{op:'unread-goal',key:root.session.key,query:`at=${'b'.repeat(64)}`});
    await d.press('Escape'); await d.click('In Progress'); await d.click('Blocked');
    assert.ok(!match(await d.label('Mark as Read'),'Mark as Unread','controls'));
    await d.click('Dismiss');
    await d.click(/^Choose a retention/); await d.label('Oldest First');
  },{floor});
});

test('FLOOR places activity and status beneath full-width session titles on a phone', async()=>{
  const modified=Date.UTC(2024,0,15,13,47);
  const sample=floorSample();
  const floor=(method,input)=>method==='floor.sessionSnapshot' ? {result:{requests:[],rows:[{
    revision:'older-timestamp',session:{key:'a'.repeat(64),title:'Archived session',modified,unread:true,answerPreview:'Hidden preview'},
  },{
    revision:'managed',session:{key:'b'.repeat(64),title:'Managed example',modified,unread:true,
      managed:{isRoot:true,kind:'planner',runId:'run-one',agentId:'agent-001',status:'running'}},
  }]}} : sample(method,input);
  await withBrowser(async ({driver:d})=>{
    const {expected}=await d.read(`(() => {
      const t=new Date(${modified}), pad=n=>String(n).padStart(2,'0');
      return {expected:t.toLocaleString('en-US',{month:'short'})+' '+t.getDate()+', '+t.getFullYear()+' '+pad(t.getHours())+':'+pad(t.getMinutes())};
    })()`);
    await d.resize(320,548); await d.click('FLOOR'); await d.click('Pi Sessions');
    await d.label('Archived session');
    const s=await d.state(), stamp=match(s,expected), title=match(s,'Archived session');
    assert.ok(stamp,'full local date and time must be painted');
    const pi=match(s,'Pi');
    assert.equal(title.x,16,'Pi title reclaims the avatar column');
    assert.ok(stamp.x===title.x && stamp.y>title.y && stamp.x+stamp.w<=pi.x);
    const accent=[255,163,120];
    assert.ok(await d.count(accent,{x:0,y:60,w:1,h:24}),'unread stripe touches the pane edge');
    assert.equal(await d.count(accent,{x:4,y:60,w:10,h:24}),0,'gap before the title stays clear');
    assert.equal(await d.count(accent,{x:42,y:81,w:10,h:10}),0,'no avatar dot over the timestamp');
    assert.ok(!match(s,'Hidden preview'));
    await d.resize(430,640); await d.press('Escape'); await d.click('Managed Sessions');
    const managed=await d.label('Managed example');
    const meta=match(managed,expected+' · Planner'), status=match(managed,'Running');
    assert.equal(match(managed,'Managed example').x,16,'managed title reclaims the avatar column');
    assert.ok(meta && status && meta.x===16 && meta.y>match(managed,'Managed example').y && meta.x+meta.w<=status.x);
    await d.press('Escape'); await d.label('In Progress'); await d.resize(800,640);
    await d.click('In Progress');
    const split=await d.label('Managed example');
    const list=split.panes.find(p=>p.screen===split.leaf), menu=split.panes.find(p=>p.screen===split.leaf-1);
    const divider=menu.x+menu.width;
    assert.equal(list.x,divider+1);
    const column=x=>({x,y:list.top+10,w:1,h:32});
    assert.ok(await d.count([64,64,87],column(divider)),'independent divider');
    for (const side of [-1,1]) {
      for (let i=1;i<=4;i++) assert.ok(await d.count(accent,column(divider+side*i)),`stripe ${side*i}`);
      assert.equal(await d.count(accent,column(divider+side*5)),0);
    }
  },{floor});
});

// @relation(RF-SYST-HELM-009, scope=range_start, role=Test)
test('FLOOR timeline releases clicks and drags back to scrolling and buttons', async()=>{
  await withBrowser(async ({driver:d})=>{
    await d.resize(320,548); await openRestore(d);
    const pos=s=>s.panes.find(p=>p.screen===s.leaf).pos;
    for (const gesture of ['click','drag']) {
      if (gesture==='drag') await d.resize(1100,548);
      const s=await d.wait(s=>enabled(s,'Timeline') && pos(s)>80 && enabled(s,'Hide Controls'), 'scrollable transcript');
      const {x,y,w}=match(s,'Timeline','controls');
      if (gesture==='click') await d.at(x,y+30);
      else {
        const left=s.panes.find(p=>p.screen===s.leaf).x;
        assert.ok(left>10);
        const start=x+w-1;
        await d.drag(start,y+30,left-10-start,0); // Release over the neighboring pane.
      }
      await d.wait(s=>pos(s)<80,`${gesture} seeks toward the beginning`);
      await d.wheel(600);
      await d.wait(s=>pos(s)>80 && enabled(s,'Show Controls'),`scroll after timeline ${gesture}`,3000);
      await d.click('Stats'); await d.label('Overview'); await d.click('Done');
      await d.click('Show Controls');
    }
  },{floor:floorSample(),documentProbe:true});
});

test('FLOOR keeps the tier labels while the loading toast is visible', async()=>{
  const sample=floorSample(), gate=Promise.withResolvers();
  const floor=async(method,input)=>{
    if (input?.op==='detail' && new URLSearchParams(input.query).get('tier')==='4') await gate.promise;
    return sample(method,input);
  };
  await withBrowser(async ({driver:d})=>{
    await d.resize(320,548); await openRestore(d);
    try {
      await d.click('4 Thinking');
      const busy=await d.label('Loading transcript…');
      for (const name of ['1 Goal','2 Chat','3 Activity','4 Thinking']) {
        assert.ok(match(busy,name),`missing painted ${name}`);
        assert.ok(match(busy,name,'controls').disabled);
      }
      const selected=busy.controls.find(c=>c.screen===busy.leaf && c.selected && /^[1-4] /.test(c.text));
      assert.ok(selected && selected.text!=='4 Thinking');
      assert.ok(await d.count([64,64,87],{x:selected.x+10,y:selected.y+3,w:4,h:3}),
        'pending request preserves the committed tier background');
      assert.ok(!match(busy,'Loading…'));
    } finally { gate.resolve(); }
    await d.wait(s=>enabled(s,'4 Thinking') && match(s,'4 Thinking','controls').selected,'tier committed');
  },{floor});
});

test('FLOOR header and Stats use rounded buttons with centered labels', async()=>{
  await withBrowser(async ({driver:d})=>{
    async function check(names) {
      const s=await d.label(names[0]);
      for (const name of names) {
        const box=match(s,name,'controls'), label=match(s,name);
        assert.ok(Math.abs(label.x+label.w/2-box.x-box.w/2)<=2,`${name} horizontal center`);
        assert.ok(Math.abs(label.y+label.h/2-box.y-box.h/2)<=2,`${name} vertical center`);
      }
      const {x,y,w}=match(s,names[0],'controls');
      const soot=[25,25,44]; // After Hours: the canvas shows through only at the corner.
      assert.ok(await d.count(soot,{x,y,w:2,h:2}),`${names[0]} rounded corner`);
      assert.equal(await d.count(soot,{x:x+Math.floor(w/2),y,w:2,h:2}),0);
    }
    await d.resize(375,640); await openRestore(d);
    assert.ok(!enabled(await d.state(),'More'));
    await check(['Engineer 001','Oldest First','Stats','1 Goal','2 Chat','3 Activity','4 Thinking']);
    await d.click('Stats'); await d.label('Overview'); await d.click('Agents');
    await check(['Cost','Errors','Timeline','Overview','Usage','Tools','Agents']);
  },{floor:floorSample()});
});

test('agent picker uses live roster labels and accepts older FLOOR statuses', {timeout:60000}, async()=>{
  const floor=floorSample();
  const {rows}=floor('floor.sessionSnapshot').result;
  for (const {session:{managed:m}} of rows) {
    if (m?.requestId!=='request-demo-0' || m.isRoot) continue;
    if (m.agentId==='agent-003') Object.assign(m,{status:'running',rosterStatus:'queued'});
    if (m.agentId==='agent-004') m.status='skipped';
  }
  await withBrowser(async ({driver:d})=>{
    await d.resize(390,640); await openRestore(d); await d.click('Engineer 001');
    await d.label('Reviewer · Queued · agent-003');
    await d.label('Researcher · Cancelled · agent-004');
    await d.label('Researcher · Completed · agent-002');
  },{floor});
});

test('delegation and return push the same child at opposite ends', {timeout:90000}, async()=>{
  const sample=floorSample();
  const {rows,requests}=sample('floor.sessionSnapshot').result;
  const root=rows.find(r=>r.session.managed?.requestId==='request-demo-0' && r.session.managed.isRoot).session;
  const child={...root,key:'c'.repeat(64),title:'Review',promptPreview:'Inspect the draft',answerPreview:'Draft verified',
    managed:{...root.managed,agentId:'agent-062',kind:'reader',parentKey:root.key,isRoot:false,depth:1,status:'complete'}};
  const floor=(method,input)=>{
    if (method==='floor.sessionSnapshot') return {result:{requests,rows:[root,child].map(session=>({session,revision:session.key}))}};
    if (method!=='floor.sessionOperation' || input.op!=='detail') return sample(method,input);
    const s=input.key===root.key ? root : child;
    const result=sampleCards(s,new URLSearchParams(input.query));
    if (s===root) result.delegations=[{id:child.managed.agentId,transcript:{key:child.key}}];
    if (result.entries.length) {
      const first=result.entries.at(-1),last=result.entries[0];
      if (s===root) {
        const start={...first,line:2,kind:'spawn',partKey:'spawn:0',delegationId:'agent-062',title:'Agent spawned',context:'Review · reader · testing'};
        result.entries=new URLSearchParams(input.query).get('tier')==='1' ? [
          {...last,kind:'report',title:'Goal report'},
          {...first,line:2,kind:'agent-activity',partKey:'agent-activity:0',title:'Agent Activity',body:[],context:'88 Delegated · 85 Completed\n3 Interrupted'},first] : [
          {...last,kind:'report',returnedBy:'agent-062',title:'Agent returned',context:'Review · reader · complete'},start];
      }
      else result.entries=[{...last,kind:'report',title:'Goal report'},
        ...Array.from({length:24},(_,i)=>({...last,kind:'answer',line:30-i,timestamp:first.timestamp,body:first.body})),first];
    }
    return {result};
  };
  await withBrowser(async ({driver:d})=>{
    await d.resize(375,640); await openRestore(d);
    await d.label('Delegated to 062');
    for (const order of ['Oldest First','Newest First']) {
      if (order==='Newest First') { await d.click('Oldest First'); await d.click(order); }
      await d.click('1 Goal');
      const goal=await d.label('Agent Activity');
      assert.ok(!match(goal,'Show Details in Chat'));
      assert.ok(match(goal,'88 Delegated · 85 Completed · 3 Interrupted'));
      assert.ok(!match(goal,'Delegated to 062') && !match(goal,'Returned from 062') && !match(goal,/Agents Done/));
      assert.ok(match(goal,/^Running ·/));
      await d.click('Agent Activity');
      const expanded=await d.label('Delegated to 062');
      assert.equal(expanded.leaf,goal.leaf);
      assert.ok(enabled(expanded,'Engineer 001') && enabled(expanded,order) && match(expanded,'2 Chat','controls').selected);
      assert.ok(!match(expanded,'Agent Activity') && !enabled(expanded,'Done'));
      for (const [heading,endpoint] of [['Delegated to 062','agent-001 · Assignment'],['Returned from 062','agent-062 · Report']]) {
        const parent=await d.label(heading);
        assert.equal(parent.leaf,3);
        assert.ok(!match(parent,'Draft verified') && !match(parent,'Inspect the draft'));
        await d.click(heading);
        const pushed=await d.label(endpoint);
        assert.equal(pushed.leaf,4);
        assert.ok(enabled(pushed,'Reader 062') && enabled(pushed,order) && !enabled(pushed,'Done'));
        await d.click('< Back'); await d.label('Engineer 001');
      }
    }
  },{floor});
});

test('Agent Activity lands on the first delegation after multiple Chat pages', {timeout:90000}, async()=>{
  const sample=floorSample();
  let counts='88 Delegated · 85 Completed\n3 Interrupted';
  const floor=(method,input)=>{
    const response=sample(method,input);
    if (method==='floor.sessionSnapshot') return {result:{...response.result,rows:response.result.rows.filter(r=>r.session.managed?.requestId==='request-demo-0')}};
    if (method!=='floor.sessionOperation' || input.op!=='detail' || !response.result?.entries?.length) return response;
    const query=new URLSearchParams(input.query), result=response.result;
    const first=result.entries.at(-1),last=result.entries[0];
    const time=n=>new Date(Date.parse(first.timestamp)+n*1000).toISOString();
    const spawn={line:32,timestamp:time(32),kind:'spawn',title:'Agent spawned',partKey:'spawn:0',
      delegationId:'agent-002',context:'Preflight · reader',body:[]};
    const report={...last,timestamp:time(1139),line:1139,kind:'report',title:'Goal report'};
    const summary={line:32,timestamp:time(32),kind:'agent-activity',title:'Agent Activity',
      partKey:'agent-activity:0',context:counts,body:[]};
    // 207 Chat entries: the report arrives on page one and the first spawn on page five.
    const cards=query.get('tier')==='1' ? [report,summary,first] : [report,
      ...Array.from({length:204},(_,i)=>({...spawn,line:1000-i,timestamp:time(1000-i),
        context:'Later · reader',delegationId:'agent-003'})),spawn,first];
    const offset=Number(query.get('offset'));
    result.entries=cards.slice(offset,offset+50);
    result.nextOffset=offset+50<cards.length ? offset+50 : null;
    return response;
  };
  await withBrowser(async ({driver:d})=>{
    await d.resize(440,720); await openRestore(d);
    for (const order of ['Oldest First','Newest First']) {
      if (order==='Newest First') { await d.click('Oldest First'); await d.click(order); }
      if (order==='Newest First') counts='88 Delegated · 83 Completed\n2 Failed · 3 Interrupted';
      await d.click('1 Goal'); await d.label('Agent Activity');
      await d.wait(s=>enabled(s,'2 Chat'),'ready to expand');
      if (order==='Newest First') {
        await d.resize(320,640);
        await d.label(/^88 Delegated · 83 Completed/);
        await d.click(/^(2 Failed · )?3 Interrupted$/);
      } else await d.click('88 Delegated · 85 Completed · 3 Interrupted');
      await d.wait(s=>match(s,'2 Chat','controls')?.selected,'Chat selected');
      await d.label('Delegated to 002');
      assert.ok(enabled(await d.state(),order));
    }
  },{floor});
});

test('89 agents: inspect the whole job and return to a ranked delegate without sending', {timeout:150000}, async()=>{
  const sample=floorSample();
  const {rows,requests}=sample('floor.sessionSnapshot').result;
  const root=rows.find(r=>r.session.managed?.requestId==='request-demo-0' && r.session.managed.isRoot).session;
  const members=new Map([[root.key,root]]);
  for (let n=2;n<=89;n++) {
    const key=n.toString(16).padStart(64,'0'), title=`review main for HELM ${n}`;
    members.set(key,{...root,key,title,promptPreview:title,answerPreview:`Station ${n} ready`,
      managed:{...root.managed,agentId:`agent-${String(n).padStart(3,'0')}`,kind:'worker',title,
        parentKey:root.key,isRoot:false,depth:1,status:'complete'}});
  }
  const floor=(method,input)=>{
    if (method==='floor.sessionSnapshot') return {result:{requests,rows:[...members.values()].map(session=>({session,revision:session.key}))}};
    const s=members.get(input?.key);
    if (method!=='floor.sessionOperation' || !s) return sample(method,input);
    if (input.op==='statistics') {
      const result=sampleStats(s,members);
      for (const [i,a] of result.rollup.agents.entries()) Object.assign(a,{toolErrors:i,toolCalls:i+10,spanMs:5000});
      Object.assign(result.rollup,{toolErrors:1});
      for (const t of result.rollup.byTool) t.errors=Number(t.name==='bash');
      return {result};
    }
    if (input.op==='detail') {
      const result=sampleCards(s,new URLSearchParams(input.query));
      if (s===root) result.delegations=[...members.values()].slice(1).map(c=>({title:c.title,id:c.managed.agentId,transcript:{key:c.key}}));
      return {result};
    }
    return {status:403};
  };
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(320,548); await openRestore(d);
    const header=await d.label('Engineer 001');
    assert.ok(enabled(header,'Engineer 001') && enabled(header,'Oldest First') && !enabled(header,'Agents'));
    await d.click('Hide Controls');
    const folded=await d.label('Stats');
    assert.ok(enabled(folded,'Show Controls') && !enabled(folded,'Oldest First') && !enabled(folded,'Engineer 001'));
    await d.click('Show Controls'); await d.click('4 Thinking');
    await d.wait(s=>enabled(s,'4 Thinking') && f.events.some(e=>e.key===root.key && e.tier==='4'),'thinking loaded');
    await d.click('Stats'); await d.click('Tools'); await d.click('Most Errors');
    await d.label('bash'); await d.label('0');
    await d.click('Agents'); await d.label(/^89 Agents/);
    for (const sort of ['Tokens','Duration','Tool Calls','Timeline','Cost','Errors']) await d.click(sort);
    await d.click('Review main for HELM 89');
    const last=[...members.keys()].at(-1);
    await d.wait(s=>!enabled(s,'Done') && enabled(s,'4 Thinking') && match(s,'Station 89 ready') &&
      f.events.some(e=>e.key===last && e.tier==='4'),'last agent in Thinking');
    assert.ok(enabled(await d.state(),'Worker 089'));
    await d.click('Stats'); await d.click('Usage'); await d.click('Usage Details');
    await d.label('Total'); await d.click('Done'); await d.click('Agents'); await d.label(/^89 Agents/);
    await d.click('Done'); await d.click('Worker 089'); await d.label('Selected Agent Progress');
    await d.click('All Agents');
    await d.wait(s=>enabled(s,'All Agents') && !enabled(s,'Done') && match(s,'4 Thinking','controls')?.selected,
      'participant button returns to All Agents without changing tier');
    assert.deepEqual(f.events.filter(e=>e.op==='statistics').map(e=>e.key),[root.key,root.key]);
    assert.ok(!f.events.some(e=>['steer','reply','prompt','cancel','wrap'].includes(e.op)));
  },{floor});
});
// @relation(RF-SYST-HELM-009, scope=range_end)

test('FLOOR shows a confirmed steering marker and Seen on the same card', {timeout:45000}, async()=>{
  const sample=floorSample();
  const floor=(method,input)=>{
    const reply=sample(method,input);
    if (method==='floor.sessionOperation' && input.op==='detail' && reply.result) {
      const doc=reply.result;
      for (const card of doc.entries) if (card.line===101)
        Object.assign(card,{kind:'steering',actor:'user',partKey:'steering:0',title:'Operator steering'});
      Object.assign(doc,{seenLine:101,seenKind:'steering',confirmations:[{line:101,requestId:'request-demo-0',
        operationId:'example',targets:[{id:'agent-001',title:'Engineer'}]}]});
    }
    return reply;
  };
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(320,640);
    await openRestore(d);
    const receipt=await d.label('In context');
    assert.ok(receipt.labels.some(l=>l.text.startsWith('Seen') && l.y===receipt.labels.find(r=>r.text==='In context').y));
    assert.equal(f.events.filter(e=>e.op==='read').length,0);
  },{floor});
});

test('FLOOR action sheet pins Dismiss below scrolling commands and stays in its pane', {timeout:45000}, async()=>{
  await withBrowser(async ({driver:d})=>{
    await d.resize(375,640); await openRestore(d);
    await d.wait(s=>enabled(s,'Steer Agent'),'running root');
    await d.click('Oldest First'); await d.label('Cancel Goal');
    const pinned=s=>{
      const pane=s.panes.find(p=>p.screen===s.leaf), dismiss=match(s,'Dismiss','controls');
      assert.equal(dismiss.x,pane.x+12); assert.equal(dismiss.w,pane.width-24);
      assert.equal(dismiss.y+dismiss.h,s.height-12);
      return dismiss;
    };
    await d.resize(640,320);
    const short=await d.label('Oldest First'), button=pinned(short);
    assert.ok(!match(short,'Cancel Goal','controls'));
    await d.press('PageDown');
    const bottom=await d.label('Cancel Goal');
    assert.equal(pinned(bottom).y,button.y);
    assert.equal(match(bottom,'Cancel Goal','controls').y+46,button.y-8);
    await d.resize(1100,640); pinned(await d.label('Wrap Up'));
    await d.click('Cancel Goal');
    const alert=await d.label('Keep Running');
    const heading=match(alert,'Cancel Goal?'), owner=alert.panes.find(p=>p.screen===alert.leaf);
    assert.ok(Math.abs(heading.x+heading.w/2-owner.x-owner.width/2)<=2,'centered alert title');
    for (const name of ['Keep Running','Cancel Goal']) {
      const b=match(alert,name,'controls'), l=match(alert,name);
      assert.ok(Math.abs(l.x+l.w/2-b.x-b.w/2)<=2,name);
    }
    await d.click('Keep Running'); await d.label('Oldest First');
    await d.click('Oldest First'); await d.label('Dismiss');
    const pane=(await d.state()).panes.find(p=>p.screen===alert.leaf);
    await d.at(pane.x+4,4);
    await d.wait(s=>!match(s,'Dismiss','controls') && enabled(s,'Steer Agent'),'outside tap dismisses without navigation');
  },{floor:floorSample()});
});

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
    await openRestore(d);
    const live=await d.wait(s=>enabled(s,'Steer Agent'),'automatic steering composer');
    assert.ok(match(live,'Steer Agent','controls').y>live.height-80 && !match(live,'Write a Reply','controls'));
    await d.click('Oldest First');
    const actions=await d.label('Wrap Up');
    assert.ok(enabled(actions,'Cancel Goal') && !match(actions,'Exit Steering'));
    assert.ok(!actions.controls.some(c=>c.text==='Steer Agent' && c.y<live.height-80));
    await d.click('Details & Filters');
    await d.click('Live'); await d.label('Run Permissions');
    await d.click('View'); await d.click('Branches'); await d.click('Line 23');
    const pinned=await d.label('Pinned');
    assert.ok(!match(pinned,'Steer Agent','controls') && !match(pinned,'Write a Reply','controls'));
    await d.click('Oldest First');
    const history=await d.label('Details & Filters');
    for (const label of ['Steer Agent','Wrap Up','Cancel Goal','Write a Reply']) assert.ok(!enabled(history,label),label);
    await d.click('Details & Filters'); await d.click('Branches'); await d.click('Latest Branch');
    await d.label('2 Chat'); await d.click('Engineer 001'); await d.click('Selected Agent Progress');
    await d.label('Objective'); await d.resize(1100,640); await d.label('Agent Progress');
    await d.click('Done'); await d.click('Stats'); await d.click('Usage'); await d.click('Usage Details'); await d.label('Total');
  },{floor});
});

test('FLOOR toolbar confirms bulk read; response details open from Stats', {timeout:45000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(375,640); await d.click('FLOOR'); await d.click('Managed Sessions');
    assert.ok(!match(await d.label('Mark All Read'),'Manage','controls'));
    const reads=()=>f.events.filter(e=>e.op==='read');
    await d.click('Mark All Read'); await d.press('Enter'); await d.click('Cancel');
    assert.equal(reads().length,0);
    await d.click('Mark All Read'); await d.click('Mark All Read');
    await d.wait(()=>reads().length===1,'one confirmed read');
    assert.ok(!reads()[0].key);
    await d.click('Fixture FLOOR'); await d.click('Stats'); await d.click('Usage'); await d.click('Responses');
    await d.label('Response 1 · Line 1'); await d.label('Not Recorded');
    assert.equal(reads().length,1);
  });
});
