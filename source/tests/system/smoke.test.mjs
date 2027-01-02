// Opt-in: exercises the built test binary. Run before developing scenarios.
import test from 'node:test';
import assert from 'node:assert/strict';
import { withBrowser } from './browser.mjs';

async function openMailboxes(d) {
  await d.click('MESS'); await d.click('Mailboxes'); await d.click('Test & Mail');
}

test('HELM home highlights AI in both themes', {timeout:30000}, async () => {
  await withBrowser(async ({driver:d}) => {
    for (const [width,accent] of [[320,[255,163,120]], [1100,[0,95,225]]]) {
      await d.resize(width);
      if (width===1100) await d.click('Use Cleanroom');
      const s = await d.label('nery');
      assert.equal(s.title,'refAInery');
      const [ref,ai,nery] = ['ref','AI','nery'].map(text=>s.labels.find(l=>l.text===text));
      assert.ok(ref.x<ai.x && ai.x<nery.x && ref.y===ai.y && ai.y===nery.y);
      // Wait for the theme transition veil to clear before checking color.
      await d.wait(async () => (await d.count(accent,{x:ai.x,y:ai.y,w:nery.x-ai.x,h:ai.h}))>25,
                   'accent-colored AI');
    }
  });
});

// @relation(RF-SWT-HELM-008, scope=line, role=Test)
test('one global sync header reports partial failure, offline and recovery', {timeout:45000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(1100);
    await d.click('MESS'); await d.click('All Chats');
    const list=await d.label('Fixture LINE');
    const checkHeader=s=>{
      for (const name of ['Sync Status','Use Cleanroom'])
        assert.deepEqual(s.controls.filter(c=>c.text===name).map(c=>c.screen),[s.leaf]);
    };
    checkHeader(list);
    await d.click('Sync Status');
    await d.label('Mail sync paused');
    const slots=s=>s.controls.filter(c=>['Done','Outbox','Offline content','Downloads','YouTube'].includes(c.text))
      .map(({text,x,y,w,h})=>({text,x,y,w,h}));
    const online=slots(await d.label('Outbox'));
    assert.equal(online.length,5);
    await f.offline();
    assert.deepEqual(slots(await d.label('Offline')),online);
    await f.online();
    assert.deepEqual(slots(await d.label('Mail sync paused')),online);
    await d.click('Done');
    await d.click('Fixture LINE');
    checkHeader(await d.wait(s=>s.leaf===3 && !s.moving,'settled conversation'));
    await d.click('Sync Status');
    await d.label('Open chat');
    await d.press('Escape');
    await d.wait(s=>s.title==='Fixture LINE' && !s.labels.some(l=>l.text==='Sync Status'),'restored detail');
    await d.click('Close detail');
    checkHeader(await d.wait(s=>s.leaf===2,'theme and sync return to Chats'));
  });
});

test('Sync Status distinguishes a failed catalog from working feeds and provider recovery', {timeout:45000}, async()=>{
  let state='offline';
  const rec={async callModule(role,method,input){
    const cursor='aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:1';
    if (method==='rec.sync') return {result:{cursor,snapshot:input.cursor!==cursor,reset:false,more:false,rows:[]}};
    if (method!=='rec.catalog' || state==='offline') return {status:503};
    const rows=[{type:'status',kind:'sync',state,lastAttemptAt:null,lastSuccessAt:null,nextEligibleAt:null,
      failure:state==='backoff' ? 'network' : null,historyEpoch:0,completeBytes:0,incompleteBytes:0}];
    return {result:{cursor:null,next:null,rows}};
  }};
  await withBrowser(async ({driver:d})=>{
    await d.click('Sync Status');
    await d.label('News & Podcasts');
    await d.label(/^REC unavailable/);
    await d.click('YouTube');
    await d.label('On REC');
    state='backoff';
    await d.label('Provider backoff');
    await d.label('Check YouTube sync');
    state='current';
    await d.wait(s=>s.labels.some(l=>l.text==='Confirmed'),'scheduled catalog recovery',20000);
    await d.label('Up to date');
  },{rec,mailSync:{enabled:true}});
});

test('a trusted canvas click works after HELM presents the startup gate and Home', {timeout:30000}, async () => {
  await withBrowser(async ({driver}) => {
    const first = await driver.read("JSON.parse(document.getElementById('helm-frame').dataset.firstFrame)");
    assert.ok(first.labels.some(l => l.text === 'Updating saved data'));
    assert.deepEqual(first.controls, [], 'Home controls must not precede migration');
    assert.deepEqual(first.panes, [], 'Home must not paint behind the startup gate');
    await driver.click('MESS');
    await driver.click('All Chats');
    const screen = await driver.wait(s => s.title === 'All Chats' && s.labels.some(l => l.text === 'Fixture LINE'), 'MESS list');
    assert.equal(screen.trusted, true);
    const {state,png} = await driver.capture();
    assert.equal(state.title,'All Chats');
    assert.ok(png.length > 1000);
  });
});

test('wide Chats preserves Home and MESS, then opens the room to the right', {timeout:45000}, async()=>{
  await withBrowser(async ({driver:d})=>{
    await d.resize(1100);
    await d.click('MESS'); await d.click('All Chats');
    const list=await d.label('Fixture LINE');
    assert.deepEqual(list.panes.map(p=>p.screen),[0,1,2]);
    for (const [left,right] of [[0,1],[1,2]])
      assert.equal(list.panes[right].x,list.panes[left].x+list.panes[left].width+1);
    assert.ok(list.labels.some(l=>l.screen===0 && l.text==='HELM'));
    const mail=list.labels.find(l=>l.screen===1 && l.text==='Mailboxes');
    assert.ok(mail && mail.x<list.panes[2].x);
    await d.click('Fixture LINE');
    const room=await d.wait(s=>s.leaf===3 && s.title==='Fixture LINE','chat detail');
    assert.ok(room.labels.some(l=>l.screen===2 && l.text==='Fixture LINE'));
    const titles=room.labels.filter(l=>l.screen===3 && l.text==='Fixture LINE');
    assert.equal(titles.length,1);
    assert.ok(titles[0].y<44,'chat name belongs in the navigation bar');
    const sibling=room.labels.find(l=>l.screen===1 && l.text==='Mailboxes');
    await d.at(sibling.x+10,sibling.y+5);
    const accounts=await d.label('Test & Mail');
    assert.deepEqual(accounts.panes.map(p=>p.screen),[0,1,2]);
  });
});

test('Mail hydrates while Home is open and reads locally after reload without MESS', {timeout:45000}, async()=>{
  const mailSync={enabled:true};
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.label('HELM');
    await d.wait(()=>f.events.some(e=>e.batch),'background body batch');
    await d.click('Sync Status');
    await d.label('Up to date');
    await d.click('Offline content');
    await d.wheel(200);
    const detail=await d.label('Mail bodies');
    assert.ok(!detail.controls.some(c=>/refresh|sync now|retry now/i.test(c.text)));
    await d.click('Offline content');
    await d.click('Done');
    await new Promise(resolve=>setTimeout(resolve,1200));
    mailSync.enabled=false;
    await d.reload();
    await d.click('MESS');
    const menu=await d.label('Cached Mail Inbox');
    const inbox=menu.labels.find(l=>l.text==='Cached Mail Inbox');
    assert.ok(menu.labels.some(l=>l.text==='17' && Math.abs(l.y-inbox.y)<10 && l.x>inbox.x));
    await d.click('Cached Mail Inbox');
    const direct=await d.label('Cached subject');
    assert.equal(direct.leaf,2);
    assert.ok(direct.labels.some(l=>l.text==='17 unread' && l.y<44));
    await d.click('Cached subject');
    assert.equal((await d.label('Offline letter')).leaf,3);
    await d.click('< Back'); await d.click('< Back');
    await d.click('Mailboxes'); await d.click('Cached Mail');
    const folders=await d.label('Local inbox');
    const folderNames=folders.labels.filter(l=>l.screen===folders.leaf).map(l=>l.text);
    assert.ok(folderNames.includes('Cached Mail') && folderNames.includes('17'));
    assert.ok(folderNames.includes('Archive') && folderNames.indexOf('Archive')<folderNames.indexOf('Archive - 2026'));
    await d.click('Local inbox');
    assert.equal((await d.label('17 unread')).leaf,4);
    await d.click('Cached subject');
    const message=await d.label('Offline letter');
    assert.ok(message.labels.some(l=>l.screen===message.leaf && l.y<44 && l.text==='Cached subject'));
    assert.ok(!message.labels.some(l=>/Cached message|Offline copy|Not refreshed/.test(l.text)));
    assert.ok(message.labels.some(l=>l.text.includes('test@example.org')));
    assert.ok(message.controls.some(c=>c.text==='< Back'));
    await d.wait(()=>f.events.some(e=>e.kind==='mess.mail' && e.action==='read' &&
      e.q.id==='1' && e.q.format==='doc-v1'),'cached message revalidated by exact ID');
    assert(!f.events.some(e=>e.kind==='mess.mail' && !['sync','read'].includes(e.action)));
  },{mailSync});
});

test('a direct inbox keeps placement actions and updates both unread counts', {timeout:40000}, async()=>{
  const mailSync={enabled:true};
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.wait(()=>f.events.some(e=>e.batch),'inbox synced');
    let release;
    mailSync.readGate=new Promise(resolve=>{ release=resolve; });
    try {
      await d.click('MESS'); await d.click('Cached Mail Inbox'); await d.click('Cached subject');
      const cached=await d.label('Offline letter');
      assert.equal(cached.leaf,3);
      assert.ok(cached.controls.some(c=>c.text==='Read' && c.disabled),'no write while revalidating');
    } finally { release(); }
    const reader=await d.wait(s=>s.controls.some(c=>c.text==='Thread' && !c.disabled),'placement revalidated');
    for (const text of ['Archive','Delete','Read'])
      assert.ok(reader.controls.some(c=>c.text===text && !c.disabled),text);
    assert.ok(!f.events.some(e=>e.action==='flag'));
    await d.click('Read'); await d.label('Unread');
    const writes=f.events.filter(e=>e.action==='flag');
    assert.equal(writes.length,1);
    assert.equal(writes[0].q.account,'Cached mail');
    assert.equal(writes[0].q.mailbox,'f'); assert.equal(writes[0].q.id,'1');
    await d.click('< Back');
    assert.equal((await d.label('16 unread')).leaf,2);
    await d.click('< Back');
    assert.equal((await d.label('16')).leaf,1);
    await d.click('Mailboxes'); await d.click('Cached Mail');
    assert.equal((await d.label('16')).leaf,3);
  },{mailSync});
});

// @relation(RF-SWT-HELM-010, scope=line, role=Test)
test('shared cells align titles, separate mail metadata and distinguish actions', {timeout:35000}, async()=>{
  await withBrowser(async ({driver:d})=>{
    await d.resize(320);
    await d.click('MESS');
    for (const title of ['Mailboxes','Test & Mail','Inbox','Test letter','Read letter','Older messages']) {
      const s=await d.label(title);
      const row=s.labels.find(l=>l.screen===s.leaf && l.text===title);
      assert.equal(row.x,64,title);
      assert.equal(row.size,17,title);
      assert.ok(!s.labels.some(l=>l.text==='>'));
      if (title==='Mailboxes') assert.ok(!s.labels.some(l=>l.size===14 && l.x===64));
      if (title==='Test letter') {
        const sender=s.labels.find(l=>l.text==='test@example.org');
        const date=s.labels.find(l=>l.text==='2026-12-27');
        assert.ok(sender && sender.x===row.x && sender.size===14 && sender.y>row.y);
        assert.ok(date && date.x>row.x && date.size<=13);
      }
      assert.ok(!s.labels.some(l=>l.text==='Refresh'));
      if (title==='Inbox' || title==='Older messages') {
        const pixels=await d.count([191,188,204],{x:290,y:row.y,w:26,h:26});
        assert.equal(pixels>0,title==='Inbox',title);
      }
      if (['Mailboxes','Test & Mail','Inbox'].includes(title)) await d.click(title);
    }
  });
});

test('Mail groups role icons ahead of ordinary folders, including yearly archives', {timeout:30000}, async()=>{
  await withBrowser(async ({driver:d})=>{
    await openMailboxes(d);
    const s=await d.label('Inbox');
    const p=s.panes.find(p=>p.screen===s.leaf);
    const names=['Inbox','Drafts','Sent Messages','Archive','Junk','Deleted Messages','Archive - 2026','Receipts'];
    const labels=s.labels.filter(l=>l.screen===s.leaf && names.includes(l.text));
    assert.deepEqual(labels.map(l=>l.text),names);
    assert.deepEqual(labels.map(l=>l.x),[64,64,64,64,64,64,16,16]);
    for (let i=0;i<6;++i) assert.ok(await d.count([255,163,120],{x:16,y:p.top+i*60+10,w:40,h:40})>25,names[i]);
    assert.ok(await d.count([64,64,87],{x:24,y:p.top+358,w:300,h:5})>=275);
    assert.equal(await d.count([255,163,120],{x:16,y:p.top+370,w:40,h:40}),0);
  });
});

test('Mail hands a PDF to the browser, without handing off executable bytes', {timeout:60000}, async()=>{
  const files=[{id:'doc',name:'invoice.txt',bytes:Buffer.from('%PDF-1.7\n%\0\xff','latin1')},
    {id:'bin',name:'second.zip',bytes:Buffer.from([0xcf,0xfa,0xed,0xfe,0])}];
  await withBrowser(async ({driver:d,fixture:f})=>{
    await openMailboxes(d); await d.click('Inbox'); await d.click('Test letter');
    const downloads=()=>d.read(`({items:JSON.parse(document.documentElement.dataset.downloads || '[]')})`);
    await d.click('invoice.txt');
    await d.wait(async s=>(await downloads()).items.length || s.labels.some(l=>l.text.startsWith('Download ·')), 'file ready');
    if (!(await downloads()).items.length) await d.click('invoice.txt');
    await d.wait(async ()=>(await downloads()).items.length,'browser handoff');
    await d.click('second.zip'); await d.label('File blocked for safety');
    assert.deepEqual((await downloads()).items,[{name:'invoice.pdf',bytes:[...files[0].bytes]}]);
    assert.deepEqual(f.events.filter(e=>e.action==='attachment').map(e=>e.q.part),['doc','bin']);
    assert.ok(!f.events.some(e=>e.action==='flag'));
  },{files});
});

test('Mail opens a 4032 × 3024 camera JPEG in the shared modal', {timeout:60000}, async()=>{
  const files=[{id:'camera',name:'camera.jpg'}];
  await withBrowser(async ({driver:d,fixture:f})=>{
    const {jpeg}=await d.read(`(() => {
      const c=document.createElement('canvas'); c.width=4032; c.height=3024;
      const ctx=c.getContext('2d'); ctx.fillStyle='#888888'; ctx.fillRect(0,0,c.width,c.height);
      return {jpeg:c.toDataURL('image/jpeg').split(',')[1]};
    })()`);
    files[0].bytes=Buffer.from(jpeg,'base64');
    await openMailboxes(d); await d.click('Inbox'); await d.click('Test letter');
    await d.click('camera.jpg'); await d.label('Fit');
    assert.ok(await d.count([136,136,136],{x:120,y:270,w:60,h:60})>100);
    await d.click('Done'); await d.label('camera.jpg');
    assert.deepEqual(f.events.filter(e=>e.action==='attachment').map(e=>e.q.part),['camera']);
  },{files});
});

test('Mail downloads a large text attachment once at the transfer ceiling', {timeout:60000}, async()=>{
  const size=25*1024*1024, files=[{id:'big',name:'long.txt',bytes:Buffer.alloc(size,120)}];
  await withBrowser(async ({driver:d,fixture:f})=>{
    await openMailboxes(d); await d.click('Inbox'); await d.click('Test letter');
    const downloads=()=>d.read(`({items:JSON.parse(document.documentElement.dataset.downloads || '[]')})`);
    await d.click('long.txt');
    await d.wait(async s=>(await downloads()).items.length || s.labels.some(l=>l.text.startsWith('Download ·')), 'file ready');
    if (!(await downloads()).items.length) await d.click('long.txt');
    await d.wait(async ()=>(await downloads()).items.length,'browser handoff');
    assert.deepEqual((await downloads()).items,[{name:'long.txt',size,allX:true}]);
    assert.deepEqual(f.events.filter(e=>e.action==='attachment').map(e=>e.q.part),['big']);
  },{files});
});

test('Mail previews request only the selected part and return to the reader', {timeout:60000}, async()=>{
  const files=[{id:'1/2',name:'config',bytes:Buffer.from('<script>literal</script>')},
    {id:'3',name:'picture',bytes:Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAEklEQVR4nGO41mn3HxkzkC4AAIqPKcESHzPmAAAAAElFTkSuQmCC','base64')}];
  await withBrowser(async ({driver:d,fixture:f})=>{
    await openMailboxes(d);
    await d.click('Inbox'); await d.click('Test letter'); await d.label('picture');
    const requests=()=>f.events.filter(e=>e.action==='attachment').map(e=>e.q);
    assert.deepEqual(requests(),[]);
    await d.click('config'); await d.label('<script>literal</script>'); await d.click('Done');
    await d.click('picture'); await d.label('Fit');
    assert.ok(await d.count([214,137,62],{x:120,y:270,w:60,h:60})>100);
    await d.click('Done'); await d.label('config');
    assert.deepEqual(requests(),files.map(({id})=>({account:'Test & Mail',mailbox:'in+box',id:'a/b',part:id})));
    assert.ok(!f.events.some(e=>e.action==='flag'));
  },{files});
});

test('Mail toolbar targets the open item, confirms trash and keeps the list in sync', {timeout:60000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await d.resize(800);
    await openMailboxes(d);
    await d.click('Inbox'); await d.click('Test letter'); await d.label('Hello mail');
    await d.click('Read'); await d.click('Unread');
    await d.wait(s=>s.controls.some(c=>c.text==='Read' && !c.disabled),'unread again');
    await d.click('Delete'); await d.click('Cancel');
    assert.ok(!f.events.some(e=>e.action==='move'));
    await d.click('Delete');
    const alert=await d.label('Move to Trash?');
    const reader=alert.panes.find(p=>p.screen===alert.leaf);
    assert.ok(reader.x>0);
    for (const caption of ['Cancel','Move to Trash']) {
      const button=alert.controls.find(c=>c.text===caption);
      assert.ok(button && button.x>=reader.x && button.x+button.w<=reader.x+reader.width,
        `${caption} belongs to the message pane`);
    }
    await d.at(reader.x+4,4); await d.label('Move to Trash?');
    await d.press('Escape'); await d.wait(s=>!s.labels.some(l=>l.text==='Move to Trash?'),'cancel without trash');
    await d.click('Delete'); await d.click('Move to Trash');
    await d.wait(s=>s.leaf===4 && !s.labels.some(l=>l.text==='Test letter'),'removed from list');
    await d.click('Read letter'); await d.label('Second body'); await d.click('Archive');
    await d.wait(s=>s.leaf===4,'archived');
    const writes=f.events.filter(e=>['flag','move'].includes(e.action)).map(e=>e.q);
    const target={account:'Test & Mail',mailbox:'in+box',id:'a/b'};
    assert.deepEqual(writes,[{...target,flag:'seen',value:true},{...target,flag:'seen',value:false},
      {...target,role:'trash'},{...target,id:'seen',role:'archive'}]);
  });
});

test('Mail toolbar drafts replies and forwards; only reviewed mail may queue', {timeout:75000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await openMailboxes(d);
    await d.click('Inbox'); await d.click('Test letter'); await d.label('Hello mail');
    await d.click('Reply'); await d.click('Write reply'); await d.fill('Reply body');
    await d.click('Review'); await d.label('Reply body'); await d.label(/To: test@example.org/);
    const preview=await d.label('Done');
    const done=preview.controls.find(c=>c.text==='Done');
    assert.ok(done.y<20 && done.x>preview.width/2 && done.h>=44);
    assert.ok(preview.controls.some(c=>c.text==='Queue' && c.y>preview.height/2));
    await d.click('Done'); await d.label('Reply body');
    await d.click('Review'); await d.label('Done'); await d.press('Escape');
    await d.wait(s=>!s.controls.some(c=>c.text==='Queue'),'Escape returns to draft');
    assert.ok(!f.events.some(e=>e.action==='queue'));
    await d.click('Cancel');
    await d.click('Forward'); await d.click('Emails, comma-separated'); await d.fill('friend@example.org');
    await d.click('Body'); await d.click('Write message'); await d.fill('Forward body');
    await d.click('Review'); await d.label(/To: friend@example.org/);
    await d.label(/Attachment: note.txt/);
    await d.label('Done'); await d.wheel(40000); await d.label(/Original/);
    assert.equal(f.events.find(e=>e.action==='review' && e.q.forward).q.body,'Forward body\n\n'+'> Original\n'.repeat(300));
    assert.ok(!f.events.some(e=>e.action==='queue'));
    await d.click('Queue'); await d.label(/^Queued ·/);
    assert.deepEqual(f.events.filter(e=>e.action==='queue').map(e=>e.q),[{token:'once'}]);
    await d.click('Reply'); await d.click('Reply body'); await d.fill('Edited reply');
    await d.click('Review'); await d.label('Edited reply');
  });
});

test('Mail blocks mutations and native thread access for remote-only accounts', {timeout:30000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await openMailboxes(d);
    await d.click('Inbox'); await d.click('Test letter'); await d.label('Hello mail');
    const caption = 'Thread unavailable · Read only';
    const s = await d.label(caption);
    const thread = s.controls.find(c=>c.screen===s.leaf && c.text===caption);
    assert.ok(thread?.disabled,'native thread must be disabled');
    assert(!s.controls.some(c=>['Read','Unread','Delete','Archive','Reply','Forward'].includes(c.text)));
    const message = await d.fragment();
    await d.at(thread.x+thread.w/2,thread.y+thread.h/2);
    await d.label('Hello mail');
    assert.equal(await d.fragment(),message);
    await d.click('< Back');
    await d.label('Test letter');
    assert.deepEqual(f.events.filter(e=>e.kind==='mess.mail' &&
      !['sync','accounts','mailboxes','list','read'].includes(e.action)),[]);
  },{mailReadOnly:true});
});

test('Uncertain queue invalidates review without losing the draft or retrying', {timeout:45000}, async()=>{
  await withBrowser(async ({driver:d,fixture:f})=>{
    await openMailboxes(d);
    await d.click('Inbox'); await d.click('Test letter'); await d.label('Hello mail');
    await d.click('Reply'); await d.click('Write reply'); await d.fill('Keep me');
    await d.click('Review'); await d.click('Queue');
    const s=await d.label(/^Queue uncertain/);
    assert(!s.controls.some(c=>c.text==='Queue'));
    assert(s.controls.some(c=>c.text==='Keep me'));
    await d.click('Cancel'); await d.click('Reply'); await d.label('Keep me');
    assert.equal(f.events.filter(e=>e.action==='queue').length,1);
  },{mailUnknown:true});
});

test('Mail uses scoped NOC reads, independent of Chats', {timeout:45000}, async () => {
  await withBrowser(async ({driver:d,fixture:f}) => {
    await openMailboxes(d);
    await d.click('Inbox'); await d.click('Test letter'); await d.label('Hello mail');
    await d.click('< Back'); await d.click('Older messages'); await d.label('Older letter');
    await d.click('< Back'); await d.label('Inbox'); await d.click('< Back');
    await d.click('Offline'); await d.label(/^Mail unavailable/);
    await d.click('< Back'); await d.label('Test & Mail'); await d.click('< Back');
    await d.click('All Chats'); await d.label('Fixture LINE');
    assert.deepEqual(f.events.filter(e=>e.kind==='mess.mail' && e.action!=='sync').map(e=>e.action),
      ['accounts','mailboxes','list','read','list','mailboxes']);
  });
});

test('desktop Mail keeps the envelope list beside the reader and distinguishes unread rows', {timeout:45000}, async()=>{
  await withBrowser(async ({driver:d})=>{
    await d.resize(800);
    await openMailboxes(d);
    await d.click('Inbox'); await d.click('Test letter');
    const state=await d.label('Hello mail');
    const list=state.panes.find(p=>p.screen===4), reader=state.panes.find(p=>p.screen===5);
    assert.equal(reader.x+reader.width,state.width);
    assert.equal(reader.x,list.x+list.width+1);
    assert.ok(state.labels.some(l=>l.screen===5 && l.y<44 && l.text==='Test letter'));
    assert.ok(state.controls.some(c=>c.screen===5 && c.text==='Close detail'));
    assert.ok(!state.controls.some(c=>c.screen===5 && ['Prev','Next','Close'].includes(c.text)));
    const actions=s=>s.controls.filter(c=>c.screen===5 && ['Read','Unread','Reply','Forward','Delete','Archive'].includes(c.text));
    assert.deepEqual(actions(state).map(c=>c.text),['Delete','Archive','Reply','Forward','Read']);
    await d.wheel(4000);
    const bottom=await d.label('End of letter');
    assert.deepEqual(actions(bottom),actions(state));
    assert.ok(bottom.panes.find(p=>p.screen===5).pos>0);
    assert.equal(bottom.panes.find(p=>p.screen===4).pos,list.pos);
    await d.press('PageUp');
    await d.wait(s=>s.panes.find(p=>p.screen===5).pos<bottom.panes.find(p=>p.screen===5).pos,'PageUp scrolls the message');
    const band={x:list.x+70,y:list.top+2,w:220,h:54};
    assert.ok(await d.count([64,45,57],band)>1000);
    assert.equal(await d.count([64,45,57],{...band,y:band.y+60}),0);
    const unread={x:list.x,y:list.top+8,w:4,h:40};
    assert.ok(await d.count([255,163,120],unread)>40);
    assert.equal(await d.count([255,163,120],{...unread,y:unread.y+60}),0);
    const marker={x:list.x+list.width-4,y:list.top+8,w:4,h:40};
    assert.ok(await d.count([255,163,120],marker)>40);
    await d.at(list.x+120,list.top+80);
    await d.label('Second body');
    assert.equal(await d.count([255,163,120],marker),0);
    assert.ok(await d.count([255,163,120],{...marker,y:marker.y+60})>40);
    await d.resize(390);
    const narrow=await d.label('Second body');
    assert.deepEqual(narrow.panes.map(p=>p.screen),[5]);
    assert.equal(actions(narrow).at(-1).text,'Unread');
    await d.resize(800);
    await d.click('Close detail');
    const after=await d.wait(s=>s.leaf===4 && s.labels.some(l=>l.screen===4 && l.text==='Read letter'),'reader closed');
    assert.equal(after.leaf,4);
    assert.ok(after.labels.some(l=>l.screen===3 && l.text==='Inbox'));
  });
});

test('receipt-only refresh combines Seen and Read, then groups peers without a write', {timeout:45000}, async () => {
  await withBrowser(async ({driver:d,fixture:f}) => {
    const event='$helm-svc', peer=name=>({reader:`@${name}:test`,name,event,scope:''});
    // Establish the history revision before opening the room. The first selected
    // head and the initial backfill are independent of receipt-only updates.
    f.state.readers={readEvent:event,historyRevision:800,receiptRevision:1,receipts:[peer('Ken')]};
    await d.open('Fixture LINE');
    const markers=await d.wait(s=>s.labels.some(l=>l.text==='Seen') && s.labels.some(l=>l.text==='Read'),'shared divider');
    assert.equal(markers.labels.find(l=>l.text==='Seen').y,markers.labels.find(l=>l.text==='Read').y);
    const histories=()=>f.events.filter(e=>e.kind==='line-history').length;
    const poll=f.state.readerPoll;
    await d.wait(()=>f.state.readerPoll>poll,'initial selected-room history has settled');
    const downloaded=histories();
    f.state.readers={readEvent:event,historyRevision:800,receiptRevision:2,receiptGroup:true,receipts:['Ken','Alice','Yuki','Alex','Ben'].map(peer)};
    await d.wait(s=>s.labels.some(l=>/^\+\d+$/.test(l.text)) && s.labels.some(l=>l.text==='Alice'),'group badges and overflow');
    assert.equal(f.events.filter(e=>e.kind==='mess.read').length,0);
    assert.equal(histories(),downloaded,'a receipt update does not download unchanged chat history');
  });
});

test('only Read acknowledges the selected room, and failed receipts remain actionable', {timeout:45000}, async () => {
  await withBrowser(async ({driver:d,fixture:f}) => {
    const receipts = () => f.events.filter(e => e.kind === 'mess.read');
    const button = s => s.controls.find(c => c.text === 'Read');
    await d.open('Fixture LINE');
    await d.wait(s => button(s)?.disabled === false, 'receipt available');
    await d.wheel(500);
    await d.click('< Back');
    await d.click('Fixture LINE');
    await d.wait(s => button(s)?.disabled === false, 'opening again leaves unread');
    assert.equal(receipts().length,0);
    await d.click('Read');
    await d.wait(s => button(s)?.disabled && receipts().length === 1 && s.labels.some(l=>l.text==='Seen'),
      'receipt confirmed and Seen displayed before leaving the chat');
    await d.click('< Back');
    await d.click('Fixture LINE');
    await d.wait(s => button(s)?.disabled,'acknowledged room stays read');
    assert.deepEqual(receipts().map(e => [e.id,e.event]),[[f.lineRoom,'$helm-svc']]);
    f.receiveLine();
    await d.wait(s => button(s)?.disabled === false,'incoming message re-enables Read without leaving the chat');
    assert.equal(receipts().length,1);
    await d.click('Read');
    await d.label(/^Read not confirmed/);
    await d.wait(s => button(s)?.disabled === false,'failure did not clear unread');
    assert.equal(receipts().length,2);
    assert.equal(receipts()[1].event,'$later');
  });
});

test('Messages combines SMS and iMessage, leaving unrelated Matrix rooms in ALL', {timeout:30000}, async () => {
  await withBrowser(async ({driver:d}) => {
    await d.click('MESS');
    await d.click('All Chats');
    const all = await d.label('SMS');
    assert.ok(all.labels.some(l => l.text === 'Sam'));
    assert.ok(!all.controls.some(c => ['Matrix','iMessage','SMS'].includes(c.text)));
    await d.click('< Back'); await d.click('Messages');
    const grouped = s => ['Fixture iMessage','Sam'].every(name => s.labels.some(l => l.text === name)) &&
      !s.labels.some(l => ['Fixture MESS','Fixture LINE','SMS','iMessage','Sam (iMessage)'].includes(l.text));
    await d.wait(grouped, 'both Apple services only');
    assert.equal(await d.fragment(),'#/mess/messages');
    await d.reload('#/mess/messages');
    await d.wait(grouped, 'Messages restored');
    await d.click('Sam');
    await d.label('SMS history');
    await d.click('< Back');
    await d.click('< Back'); await d.click('All Chats');
    await d.label('Fixture MESS');
  }, {sms:true});
});

test('Cleanroom survives reload and both finishes open real lists', {timeout:30000}, async () => {
  await withBrowser(async ({driver:d}) => {
    const light = s => s.controls.some(c => c.text === 'Use After Hours');
    await d.click('Use Cleanroom');
    await d.wait(light, 'moon icon');
    await d.wait(async () => await d.count([255,255,255],{x:0,y:0,w:12,h:40}) > 200, 'white backdrop');
    await d.reload();
    await d.wait(light, 'moon icon after reload');
    await d.click('MESS');
    await d.click('All Chats');
    const all = await d.label('Fixture LINE');
    const row = all.labels.find(l => l.text === 'Fixture LINE');
    assert.ok(all.labels.some(l => l.text === 'LINE' && l.y > row.y && l.y < row.y+40));
    const bar = {x:0,y:row.y,w:4,h:32};
    assert.ok(await d.count([0,95,225],bar) > 60, 'blue unread bar');
    await d.click('< Back'); await d.click('LINE');
    const filtered = await d.wait(s => !s.labels.some(l => l.text === 'Fixture MESS') &&
      s.labels.some(l => l.text === 'Fixture LINE'), 'filtered service');
    assert.equal(filtered.labels.filter(l => l.text === 'LINE').length,1,'only the heading remains');
    await d.click('Use After Hours');
    await d.wait(async () => await d.count([255,163,120],{...bar,y:76}) > 60, 'amber unread bar');
    await d.click('< Back');
    await d.click('< Back');
    await d.click('FLOOR'); await d.click('Managed Sessions');
    await d.label('Fixture FLOOR');
  });
});
