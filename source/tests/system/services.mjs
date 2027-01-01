// Never discover a service or use a caller-supplied origin. Only the listeners
// created here can receive test requests. The provider boundary is synthetic.
import { bunkSession } from './bunk-session.mjs';
import { appendFile, cp, mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { resolve, join } from 'node:path';
import { listenForWebListeners } from '../../../../refAInery-noc/source/web.js';
import { createPatStore } from '../../../../refAInery-noc/source/pats.js';
import { syntheticHub, reading, pagedReading, messageDocument, room, lineRoom, session } from '../../../scripts/synthetic-hub.mjs';

export const root = resolve(import.meta.dirname, '../../..');
export const build = join(root, 'build/wasm-system');
const archive = '!archive:fixture.test', photos = '!photos:fixture.test';
const event = (n,text) => ({id:`$entry-${n}`, timestamp: 1700000000000+n, sender:'Reader', text});

export async function services({bunk, floor, markdown, chatDocument, documentProbe, archiveRows=0, scrollRows=0, sms, mailSync, mailReadOnly, mailUnknown, files, rec, autoPacks} = {}) {
  const directory = await mkdtemp(join(tmpdir(), 'helm-system-'));
  const events = [];
  const record = e => events.push({time:Date.now(), ...e});
  let echo = null, incoming = null;
  const auth = bunk && bunkSession(bunk,record);
  const pats = auth?.pats ?? createPatStore(() => []);
  let bridge;
  let fixture, listeners, port = 0;
  const history = Array.from({length:archiveRows || 32}, (_,i) => event(i,archiveRows
    ? 'Same opening.\n\nRow '+i+'\n\n'+(`row ${i} 内容です。 `).repeat(34)
    : `Reading row ${String(i).padStart(2,'0')}`));
  const extra = [event(50, 'A photo'), event(51, 'A sticker'), event(52, 'A long message ' + '雪'.repeat(1200) + ' END')];
  extra[0].media = {kind:'image', name:'image.png', available:true};
  extra[1].media = {kind:'sticker', name:'sticker.png', available:true};
  const close = async () => {
    try { await bridge?.close(); await listeners?.close(); }
    finally { fixture?.close(); pats.close(); await rm(directory, {recursive:true,force:true}); }
  };
  try {
    let helmDirectory = build;
    if (documentProbe || files) {
      // Do not rebuild or alter the supplied WASM bundle.
      helmDirectory = join(directory,'wasm');
      await cp(build,helmDirectory,{recursive:true});
      const probe = await readFile(new URL(files ? './download-probe.js' : './document-probe.js',import.meta.url),'utf8');
      await appendFile(join(helmDirectory,'boot.js'),'\n'+probe);
    }
    await pats.refresh();
    fixture = await syntheticHub({noc:resolve(root,'../refAInery-noc'), directory, browser:true, record, autoPacks});
    const base = fixture.hub;
    const chat = chatDocument && pagedReading(chatDocument.markdown);
    function chatPage(offset) {
      const page = chat.page(offset);
      if (page?.state==='ready')
        record({kind:'document-page',offset,end:page.nextOffset ?? page.bytes,first:page.markdown[0]});
      return page;
    }
    const hub = {...base,
      async callModule(role, method, input) {
        if (role==='rec') {
          // Media RPC uses a typed result; bare status:404 becomes HTTP 502.
          if (!rec) return method==='rec.catalog' ? {result:{error:'not_found'}} : {status:404};
          record({kind:method, input});
          return rec.callModule(role,method,input);
        }
        if (role !== 'mess') throw new Error('Unexpected module');
        if (chat && method==='mess.event' && input.id===photos) {
          record({kind:method,input});
          const offset = Number(input.offset);
          if (input.event!==extra[2].id || input.part!=null || input.revision!==chat.revision || !offset)
            return {status:404};
          if (chatDocument.dropContinuation) return {status:503};
          const page = chatPage(offset);
          return page ? {result:{document:page}} : {status:400};
        }
        if (method === 'mess.mail') {
          const {action, input:q} = input;
          record({kind:method, action, batch:Boolean(q.bodies), q});
          if (mailSync?.enabled && ['sync','read','flag'].includes(action)) {
            if (action==='sync' && mailSync.gate) await mailSync.gate;
            if (action==='read' && mailSync.readGate) await mailSync.readGate;
            return base.callModule(role,method,input);
          }
          if (mailSync || action==='sync') return {status:503};
          if (action === 'accounts') return {result:{accounts:[{name:'Test & Mail',local:!mailReadOnly},{name:'Offline'}]}};
          if (action==='queue') return q.token==='once' ? {result:{status:mailUnknown ? 'unknown' : 'queued'}} : {status:404};
          if (q.account !== 'Test & Mail') return {status:503};
          if (action === 'mailboxes') return {result:{mailboxes:[
            {name:'Archive - 2026',id:'annual'}, {name:'Deleted Messages',id:'bin',role:'trash'},
            {name:'Junk',id:'spam',role:'junk'}, {name:'Receipts',id:'other'},
            {name:'Archive',id:'vault',role:'archive'}, {name:'Sent Messages',id:'out',role:'sent'},
            {name:'Inbox',id:'in+box',role:'inbox'}, {name:'Drafts',id:'draft',role:'drafts'}]}};
          if (action==='draft' || action==='review') {
            const source=q.reply ?? q.forward;
            if (source?.mailbox!=='in+box' || source.id!=='a/b') return {status:400};
            const template={from:{email:'me@example.org'},cc:[],bcc:[],attachments:q.forward ? [{name:'note.txt',size:42}] : [],
              to:q.to ? [{email:q.to}] : q.reply ? [{email:'test@example.org'}] : [],
              subject:q.reply ? 'Re: Test letter' : 'Fwd: Test letter',body:q.body ?? (q.forward ? '> Original\n'.repeat(300) : '')};
            return {result:action==='draft' ? template : {preview:template,token:'once'}};
          }
          if (q.mailbox !== 'in+box') return {status:400};
          if (action==='move' || action==='flag') return {result:{status:'queued'}};
          if (action==='list' && scrollRows) return {result:{messages:Array.from({length:scrollRows},(_,i)=>({
            id:`mail${i}`, subject:`Letter ${i}`, from:[{email:`sender${i}@example.org`}],seen:i%2===0,date:'2026-12-27'
          })),nextPage:null}};
          if (action === 'list') return {result:{messages:[
            {id:'a/b',subject:q.page === '2=' ? 'Older letter' : 'Test letter',date:'2026-12-27',from:[{email:'test@example.org'}],seen:false},
            {id:'seen',subject:'Read letter',from:[{email:'other@example.org'}],seen:true}],nextPage:q.page ? null : '2='}};
          if (action==='read' && q.id==='mismatch') return {result:{id:'other',subject:'Wrong message',document:reading('Not the requested object')}};
          if (action==='attachment' && q.id==='a/b') {
            const file=files?.find(item=>item.id===q.part);
            return file ? {result:{name:file.name,data:file.bytes.toString('base64')}} : {status:404};
          }
          if (action === 'read' && ['a/b','seen'].includes(q.id)) return {result:{id:q.id,
            attachments:files?.map(({id,name,bytes})=>({id,name,size:bytes.length,mime:'application/octet-stream'})) ?? [],
            subject:q.id==='seen' ? 'Read letter' : 'Test letter',from:[{email:'test@example.org'}],date:'2026-12-27',
            document:reading(q.id==='seen' ? 'Second body' : markdown ?? ('Hello mail  \n'+'日本語 and English  \n'.repeat(36)+'End of letter'))}};
          return {status:400};
        }
        if (method === 'mess.read') {
          record({...input, kind:method});
          return input.id === lineRoom && input.event === '$helm-svc' ? {result:{...input}} : {status:503};
        }
        if (method === 'mess.packs' || method === 'mess.media') record({...input, kind:method});
        // Allow the picker to navigate from the cached catalog while the worker refreshes it.
        if (method==='mess.packs' && input.action==='list' && fixture.state.slowCatalog) {
          fixture.state.slowCatalog=false;
          await new Promise(resolve=>setTimeout(resolve,1800));
        }
        if (method === 'mess.media' && input.id === photos) {
          const image = input.event === extra[0].id;
          const preview = await base.callModule(role,'mess.packs',{action:'media', id:lineRoom,
            pack:'sticker-42',asset:image?'sticker-star':'sticker_heart'});
          preview.result.kind = image ? 'image' : 'sticker';
          return preview;
        }
        if (sms && method === 'mess.history' && input.id === '!sms:fixture.test')
          return {result:{messages:[messageDocument(event(1,'SMS history'))],next:null}};
        if (method === 'mess.history' && [archive,photos].includes(input.id)) {
          const messages = input.id === archive ? history : extra;
          const start=Number(input.from || 0);
          record({kind:'history', id:input.id, count:messages.length, offset:start});
          const page=[...messages].reverse().slice(start,start+30).map(messageDocument);
          if (input.id===photos && chat && !start)
            page[0]={...page[0],text:'Synthetic preview',document:chatPage(0)};
          else if (input.id===photos && markdown && !start)
            page[0]={...page[0],text:'Heading one',document:reading(markdown)};
          return {result:{messages:page,
            next:start+30<messages.length ? String(start+30) : null}};
        }
        const response = await base.callModule(role, method, input);
        if (method === 'mess.history' && input.id === lineRoom) record({kind:'line-history'});
        if (method === 'mess.history' && input.id === lineRoom && incoming)
          response.result.messages.unshift(messageDocument(incoming));
        if (method === 'mess.history' && input.id === room && echo) {
          response.result.messages.unshift(messageDocument(echo));
          record({kind:'echo', id:echo.id});
        }
        if (method === 'mess.conversations') {
          const conversations = response.result.conversations;
          for (let i=0;i<scrollRows;i++) conversations.push({id:`!scroll${i}:fixture.test`,title:`Room ${i}`,
            provider:'matrix',account:'fixture',service:'line',timestamp:5000-i,sendText:false});
          conversations.find(r => r.id === room).timestamp = echo ? 901 : 900;
          if (sms) conversations.push({id:'!sms:fixture.test',title:'Sam (iMessage)',service:'sms',
            provider:'matrix',account:'fixture',timestamp:800,sendText:false});
          const line = conversations.find(r => r.id === lineRoom);
          line.title = 'Fixture LINE (LINE)';
          line.unread = true;
          if (fixture.state.readers) {
            fixture.state.readerPoll=(fixture.state.readerPoll ?? 0)+1;
            Object.assign(line, fixture.state.readers);
          }
          if (incoming) line.historyRevision = 912;
          conversations.push(...[ [archive,'Archive',history.length], [photos,'Photos',1] ].map(([id,title,revision]) =>
            ({id,title,provider:'matrix',account:'fixture',timestamp:500+revision,historyRevision:revision,sendText:false})));
        }
        return response;
      },
      async call(method, input) {
        if (method === 'floor.sessionOperation') record({kind:method, op:input.op, key:input.key, message:input.message,
          tier:new URLSearchParams(input.query).get('tier')});
        if (floor && method.startsWith('floor.')) return floor(method,input);
        const response = await base.call(method,input);
        if (method === 'floor.submit' && response.result?.requestId)
          record({kind:method, goal:input.goal, root:input.root, priority:input.priority, timeBound:input.timeBound,
            thinkingLevels:input.thinkingLevels, operationId:input.operationId});
        if (method==='floor.sessionOperation' && input.op==='detail' && markdown) {
          for (const entry of response.result?.entries ?? [])
            entry.body[0].document = reading(markdown);
        }
        if (method === 'floor.sessionSnapshot') {
          const row = response.result.rows[0].session;
          row.managed = {isRoot:true, kind:'root', requestId:'request-sdl', runId:'run-sdl', agentId:'agent-001'};
          row.unread = true;
          for (let i=0;i<scrollRows;i++) response.result.rows.push({revision:'1',session:{...row,
            key:(1000+i).toString(16).padStart(64,'0'),title:`Session ${i}`,modified:10000-i,
            managed:{...row.managed,requestId:`request-${i}`,runId:`run-${i}`}}});
          if (fixture.state.queuedLink) {
            response.result.requests=[{id:'request-sdl',title:'Queued fixture',status:'queued',rootAgent:'root'}];
            response.result.rows=[];
          }
          // Creation order deliberately opposes modification order.
          row.job = {receivedAt:'2026-12-20T12:00:00Z'};
          response.result.rows.push({revision:'1',session:{key:'2'.repeat(64),title:'Standalone Pi',modified:400,
            digest:{firstActivity:'2026-12-21T12:00:00Z'}}});
        }
        return response;
      },
    };
    async function online() {
      if (listeners) return;
      if (auth && port) throw Error('BUNK fixture is single-session');
      listeners = await listenForWebListeners({port:0, localPort:port, hub, pats, helmDirectory, bunk:auth?.bunk});
      if (auth) bridge = await auth.connect(listeners.web.port);
      port = listeners.local.port;
      record({kind:'online'});
    }
    await online();
    return { events, state:fixture.state, room, lineRoom, session, archive, close, online,
      url:bridge?.url ?? `http://127.0.0.1:${port}/`, protectedUrl:bridge?.protectedUrl,
      ...(bridge && {revokeBunkPat:bridge.revokeBunkPat}),
      receiveLine() { incoming = {id:'$later',timestamp:912,sender:'Fixture sender',text:'New incoming message',fromMe:false}; },
      async offline() {
        await bridge?.close(); bridge = null;
        await listeners.close(); listeners = null;
        record({kind:'offline'});
      },
      append() { history.push(event(history.length,`New arrival ${history.length}`)); },
      echo(op) {
        const {event:id} = events.find(e=>e.kind==='effect' && e.op===op);
        const {text} = events.find(e=>e.kind==='send' && e.op===op);
        echo = {id, text, fromMe:true, timestamp:901, sender:'Fixture self'};
      },
    };
  } catch (e) { await close(); throw e; }
}
