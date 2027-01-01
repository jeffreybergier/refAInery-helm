// Shared synthetic modules for the HTTPS probe and isolated system tests. No real provider.
import { pathToFileURL } from 'node:url';
import { resolve } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { deflateSync } from 'node:zlib';
import { createHash } from 'node:crypto';

// The synthetic peer publishes complete pages, including the empty body.
// It never contacts a provider or derives a token from application data.
export function reading(markdown) {
  const profile = 'rf-md-1', assets = [];
  const revision = createHash('sha256').update(JSON.stringify([profile, markdown, assets])).digest('hex');
  return {profile, state:'ready', assets, revision, bytes:Buffer.byteLength(markdown),
    offset:0, nextOffset:null, markdown};
}

// Build scalar-aligned pages for the connected transfer fixtures. The
// revision covers the complete body, not just the current page.
export function pagedReading(markdown) {
  const full = reading(markdown), data = Buffer.from(markdown,'utf8');
  return {
    revision:full.revision,
    page(offset=0) {
      if (full.bytes>2*1024*1024) return {profile:full.profile,state:'oversized'};
      if (!Number.isInteger(offset) || offset<0 || offset>data.length ||
          (offset===data.length && offset!==0) || (data[offset]&0xc0)===0x80) return null;
      let end = Math.min(offset+64*1024,data.length);
      while ((data[end]&0xc0)===0x80) end--;
      return {...full,markdown:data.toString('utf8',offset,end),offset,nextOffset:end<data.length?end:null};
    }
  };
}

export function messageDocument(message) {
  const parts = message.parts?.map(part => part.text === undefined ? part : {document:reading(part.text)});
  return {...message, document:reading(message.text ?? ''), ...(parts && {parts})};
}

export const session = '1'.repeat(64), room = '!helm:fixture.test';
// --- service-filter fixture: extra provider rooms (additive, distinct ids) ---
export const lineRoom = '!helm-line:fixture.test';
const imessageRoom = '!helm-imessage:fixture.test';
// --- end service-filter fixture ---
// 4x4 opaque PNG so artwork pipelines have something real to decode.
const stickerPng = 'iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAEklEQVR4nGO41mn3HxkzkC4AAIqPKcESHzPmAAAAAElFTkSuQmCC';

// ---- receive-r proof fixture extension (additive; self-contained) ----
// Two distinct event ids, both clearly delimited below so this block merges
// cleanly with other fixture work:
//   $helm-denied  media the fixture refuses with 403; the client must
//                 degrade to text instead of staging artwork.
//   $helm-multi   several parts with several inline emoji; the emoji at
//                 part indices 1, 3 and 7 are served as distinct solid
//                 colours so thumbnails are individually identifiable.
const deniedEvent = '$helm-denied';
const multiEvent = '$helm-multi';
const multiColors = {
  1: [196, 48, 43],   // red
  3: [43, 108, 196],  // blue
  7: [56, 160, 76],   // green
};
// Minimal dependency-free solid-colour PNG (node:zlib only) for the cases
// above; stb_image decodes 8-bit truecolor.
const crcTable = (() => {
  const table = new Uint32Array(256);
  for (let n = 0; n < 256; ++n) {
    let c = n;
    for (let k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    table[n] = c;
  }
  return table;
})();
function crc32(bytes) {
  let c = 0xffffffff;
  for (const b of bytes) c = crcTable[(c ^ b) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}
function pngChunk(type, data) {
  const len = Buffer.alloc(4);
  len.writeUInt32BE(data.length);
  const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(body));
  return Buffer.concat([len, body, crc]);
}
export function solidPng([r, g, b], size = 8) {
  const header = Buffer.alloc(13);
  header.writeUInt32BE(size, 0);
  header.writeUInt32BE(size, 4);
  header[8] = 8; // bit depth
  header[9] = 2; // truecolor RGB
  const pixel = Buffer.from([r, g, b]);
  const row = Buffer.concat(
    [Buffer.from([0]), Buffer.concat(Array(size).fill(pixel))]);
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    pngChunk('IHDR', header),
    pngChunk('IDAT', deflateSync(Buffer.concat(Array(size).fill(row)))),
    pngChunk('IEND', Buffer.alloc(0)),
  ]).toString('base64');
}
// ---- end receive-r proof fixture extension ----

// --- BEGIN fixture reactions (synthetic, distinct ids, no production data) ---
// Shape mirrors NOC mess.relations kind 'reactions': { id, sender, key }.
// These attach to the fixture message '$helm-test' via the event param.
const reactionItems = [
  { id: '$helm-react-alpha', sender: '@alice:fixture.test', key: '👍' },
  { id: '$helm-react-beta', sender: '@bob:fixture.test', key: '👍' },
  { id: '$helm-react-gamma', sender: '@carol:fixture.test', key: '🎉' },
];
// --- END fixture reactions ---

// --- BEGIN fixture LINE packs (synthetic, distinct ids, no production data) ---
// Shape mirrors NOC mess.packs: list -> { packs:[{id,kind,name,imported}],
// available }, assets -> { assets:[{id,name}] }, media -> { data,mime,kind,
// name }, import -> { imported:true }. Pack ids follow the send-contract
// charset (sticker-<digits> / emoji-<alnum>); asset ids are [A-Za-z0-9_-].
// Distinct solid colours make each asset's preview individually identifiable.
const fixturePacks = [
  { id: 'sticker-42', kind: 'sticker', name: 'Fixture Hearts' },
  { id: 'emoji-helmtest', kind: 'emoji', name: 'Fixture Emoji' },
];
const fixturePackAssets = {
  'sticker-42': [
    { id: 'sticker_heart', name: 'Heart', color: [196, 48, 43] },
    { id: 'sticker-star', name: 'Star', color: [232, 186, 44] },
  ],
  'emoji-helmtest': [
    { id: 'emoji_grin', name: 'Grin', color: [56, 160, 76] },
  ],
};
// Packs the fixture account already owns; importing adds to this set so the
// refreshed list reports the new imported flag.
export async function syntheticHub({ noc, directory, slowAck = false, browser = false, record = () => {},
  autoPacks = process.env.HELM_FIXTURE_AUTO_PACKS === '1' }) {
const autoScope = autoPacks ? `line-${'a'.repeat(64)}` : '';
const photoTime = Date.now() - 86400000;
const fixtureImported = new Set(autoScope ? ['emoji-helmtest', 'sticker-42'] : ['emoji-helmtest']);
// --- END fixture LINE packs ---

// --- BEGIN fixture thread replies (synthetic, distinct ids, no production data) ---
// Shape mirrors NOC mess.relations kind 'thread': projected message objects
// ({ id, sender, timestamp, text }) — the same projection the history feed
// uses — under the fixture root '$helm-root'. Served across two pages so
// the worker's bounded page-following is exercised; stateless, keyed only
// on the incoming cursor.
const threadItems = [
  { id: '$helm-reply-one', fromMe: true, sender: 'Fixture replier', timestamp: 510,
    text: 'First thread reply under the root' },
  { id: '$helm-reply-two', sender: 'Fixture replier', timestamp: 520,
    text: 'Second thread reply under the root' + '雪'.repeat(1400) + 'END' },
];
const threadPageTwo = 'thread-page-2';
// --- END fixture thread replies ---

let revision = 1;
const transcriptCursor = `1.1.${'a'.repeat(43)}.${'b'.repeat(43)}`;
const state = { slowAck };
const { openOutbox } = await import(pathToFileURL(resolve(noc, '../refAInery-mess/source/outbox.mjs')));
// --- BEGIN send-status fixture (slice 8): a definitely-rejected send and
// status-lookup tracing so the retry-reuses-operation contract is observable.
// Texts with the '!fail ' prefix make the synthetic provider reject with
// definitelyRejected, so the ledger settles the operation as 'failed';
// every send-status lookup is logged for the fixture script's counts.
const failPrefix = '!fail ';
// --- END send-status fixture ---
let serial = 0;
const outbox = openOutbox(resolve(directory, 'mess-fixture.sqlite'), {
  session: 'helm-test', user: '@fixture:fixture.test',
  getTarget: id => id === room || (browser && (id === lineRoom || id === imessageRoom)) ? { id } : null,
  dispatch: async (target, text, op) => {
    // --- send-status fixture: the rejected-send case ---
    if (typeof text === 'string' && text.startsWith(failPrefix)) {
      record({kind:'reject', op});
      const error = new Error('Synthetic provider rejection.');
      error.definitelyRejected = true;
      throw error;
    }
    // --- end send-status fixture ---
    const event = browser ? `$helm-outbox-${++serial}` : '$helm-outbox';
    record({kind:'effect', op, event});
    return event;
  },
});
const floorOperations = new Map();
const longCompose = '"\\\n'.repeat(999) + '雪';
function floorMutation(method, input) {
  if (input.message?.startsWith('"') && input.message !== longCompose) return { status: 400 };
  const wire = JSON.stringify(input);
  const existing = floorOperations.get(input.operationId);
  if (existing) return existing.wire === wire ? { result: existing.result } : { status: 409 };
  const result = method === 'floor.submit'
    ? { requestId: 'request-helm', runId: null, status: 'queued' }
    : { requestId: 'request-helm', runId: 'run-helm', replyAccepted: true };
  floorOperations.set(input.operationId, { result, wire });
  return { result };
}
const hub = {
  onMessChange: () => () => {},
  status: async () => ({ available: true, fixture: true }),
  call: async (method, input) => {
    if (method === 'floor.roots') return { result: { defaultRoot:'root', roots:['other','root'],
      agents:[{id:'root',name:'Local',thinkingLevels:['low','high'],thinkingLevel:'high'},
        {id:'other',name:'Planner',thinkingLevels:['high','max'],thinkingLevel:'high',allowedAgents:['worker']},
        {id:'worker',name:'Worker only',thinkingLevels:['off','medium'],thinkingLevel:'medium'}] } };
    if (method === 'floor.sessionSnapshot') return { result: { requests: [], rows: [
      { session: { key: session, title: revision === 1 ? 'Fixture FLOOR' : 'Fixture FLOOR updated',
        modified: 500 + revision }, revision: String(revision) },
    ] } };
    if (method === 'floor.sessionOperation' && input.op === 'statistics' && input.key === session)
      return { result: { usage: { records: 42 }, spanMs: 5000, activity: { padding: 'x'.repeat(70000) } } };
    if (method === 'floor.sessionOperation' && input.op === 'detail' && input.key === session) {
      const query = new URLSearchParams(input.query);
      const documents = query.get('format') === 'doc-v1';
      if ((!documents && query.get('format') !== 'text') || (query.has('after') && query.has('offset'))) return { status: 400 };
      const unchanged = query.get('after') === transcriptCursor;
      return { result: { entries: unchanged ? [] : [{ line: 1, title: 'Fixture operator', body: [
        documents ? {format:'document', document:reading('A cached FLOOR transcript')} :
          { format: 'plain', text: 'A cached FLOOR transcript' },
      ] }], nextOffset: null, cursor: transcriptCursor, canReply: true,
      ...(query.has('after') && { reset: !unchanged, deltaMore: false }) } };
    }
    if (method === 'floor.sessionOperation' && input.op === 'read') return {result:{marked:1}};
    if (method === 'floor.sessionOperation' && input.op === 'config') return {result:{agents:[],tools:[],skills:[]}};
    if (method === 'floor.sessionOperation' && input.op === 'responses' && input.key===session)
      return {result:{responses:[{line:1,model:'fixture',usage:null}],nextOffset:null}};
    if (method === 'floor.cancel' || (method === 'floor.steer' && input.kind==='wrap-up')) {
      if (input.requestId!=='request-helm' || !input.operationId || floorOperations.has(input.operationId)) return {status:400};
      const result={requestId:input.requestId,operationId:input.operationId,
        ...(method==='floor.cancel' ? {cancelRequested:true} : {kind:'wrap-up',steeringAccepted:true})};
      floorOperations.set(input.operationId,{result});
      return {result};
    }
    if (method === 'floor.steer') {
      if (input.message !== longCompose) return { status: 400 };
      return { result: { requestId: input.requestId, agentInstanceId: input.agentInstanceId,
        operationId: input.operationId, kind: input.kind, steeringAccepted: true } };
    }
    if (method === 'floor.sessionOperation' && input.op === 'prompt' && input.key === session) {
      record({kind:'prompt'});
      return input.prompt === longCompose ? { result: { accepted: true } } : { status: 400 };
    }
    if (method === 'floor.submit' ||
        (method === 'floor.sessionOperation' && input.op === 'reply' && input.key === session)) {
      return floorMutation(method, input);
    }
    return { status: 404 };
  },
  callModule: async (module, method, input) => {
    if (module !== 'mess') return { status: 404 };
    if (input.format === 'doc-v1' && ['mess.history','mess.event','mess.relations'].includes(method)) {
      const {format, ...params} = input;
      const response = await hub.callModule(module,method,params);
      if (!response.result || input.kind === 'reactions') return response;
      if (method === 'mess.event') return {result:messageDocument(response.result)};
      const key = method === 'mess.history' ? 'messages' : 'items';
      return {result:{...response.result,[key]:response.result[key].map(messageDocument)}};
    }
    if (method === 'mess.mail' && input.action==='read' && input.input.account==='Cached mail' &&
        input.input.mailbox==='f' && input.input.id==='1')
      return {result:{id:'1',subject:'Cached subject',date:'2026-12-27',from:[{email:'test@example.org'}],
        document:reading('Offline letter')}};
    if (method === 'mess.mail' && input.action==='sync') {
      const key='a'.repeat(64), ref='b'.repeat(64), q=input.input;
      if (q.page===key) return {result:{messages:[{id:'1',subject:'Cached subject',date:'2026-12-27',
        from:[{email:'test@example.org'}],hydrate:true,ref}]}};
      if (q.bodies===ref) return {result:{bodies:[{ref,document:reading('Offline letter')}]}};
      if (q.since===key) return {result:{unchanged:true}};
      const folders=[
        {id:'year',name:'Archive - 2026'}, {id:'trash',name:'Deleted Messages',role:'trash'},
        {id:'junk',name:'Junk',role:'junk'}, {id:'sent',name:'Sent Messages',role:'sent'},
        {id:'archive',name:'Archive',role:'archive'}, {id:'drafts',name:'Drafts',role:'drafts'},
        {id:'f',name:'Local inbox',role:'inbox',unread:17,pages:[{key,archive:false}]}
      ].map(folder=>({pages:[],...folder}));
      return {result:{profile:'rf-md-1',revision:key,accounts:[{name:'Cached mail',displayName:'Cached Mail',local:true,folders}]}};
    }
    if (method==='mess.mail' && input.action==='flag' && input.input.account==='Cached mail' &&
        input.input.mailbox==='f' && input.input.id==='1' && input.input.flag==='seen') return {result:{status:'queued'}};
    if (method === 'mess.event') {
      record({kind:method, event:input.event});
      // Deliberately return a different ID for the native mismatch check.
      if (input.event === '$outside' || input.event === '$mismatch')
        return {result:{id:'$outside',timestamp:1,sender:'Reader',text:'Outside the history window'}};
      if (!browser || input.id !== room) return {status:404};
      const reply = threadItems.find(item => item.id === input.event);
      if (reply) return {result:{...reply, threadRoot:'$helm-root'}};
      const page = await hub.callModule(module, 'mess.history', {id:room});
      const result = page.result.messages.find(item => item.id === input.event);
      return result ? {result} : {status:404};
    }
    if (method === 'mess.conversations') return { result: { conversations: [
      { id: room, title: 'Fixture MESS', provider: 'matrix', account: 'fixture', sendText: true,
        ...(!browser && {readEvent:multiEvent, receiptRevision:1,
          receipts:[{reader:'@ken:fixture.test',name:'Ken',event:'$helm-test',scope:'main'}]}) },
      // --- service-filter fixture: conversations spanning LINE and iMessage ---
      { id: lineRoom, title: 'Fixture LINE', provider: 'line', account: 'fixture',
        sendText: true, sendArtwork: true, timestamp: 800, ...(autoScope && { packScope: autoScope }) },
      { id: imessageRoom, title: 'Fixture iMessage', provider: 'imessage',
        account: 'fixture', sendText: true, timestamp: 700,
        ...(autoScope && { sendArtwork:true, packScope:autoScope, artworkMode:'image' }) },
      // --- end service-filter fixture ---
    ], next: null } };
    // --- service-filter fixture: histories for the extra provider rooms ---
    if (method === 'mess.history' && (input.id === lineRoom || input.id === imessageRoom))
      return { result: { messages: [
        { id: '$helm-svc', sender: 'Fixture sender', timestamp: 610,
          text: 'A cached message for the service filter' },
        ...(!browser ? [{ id: '$helm-photo', sender: 'Fixture sender', timestamp: photoTime,
          text: 'Unopened photo', media: { kind: 'image', name: 'recent.png', available: true } }] : []),
      ], next: null } };
    // --- end service-filter fixture ---
    if (method === 'mess.history' && input.id === room) return { result: { messages: [
      // --- reply-inspector fixture: root quoted by the reply thread below ---
      { id: '$helm-root', sender: 'Fixture root', timestamp: 500,
        text: 'The quoted root message',
        parts: [{ text: 'The quoted root message' }] },
      // --- end reply-inspector fixture ---
      { id: '$helm-test', fromMe: true, sender: 'Fixture sender', timestamp: 600,
        text: 'A cached MESS message',
        parts: [{ text: 'A cached ' }, { emoji: '🎉', available: true },
          { text: 'MESS message' }],
        replyTo: '$helm-root' },
      // ---- receive-r proof: denied-media case ----
      // The emoji and the standalone media reference look available, but the
      // fixture refuses both below; the client must degrade to text.
      { id: deniedEvent, sender: 'Fixture sender', timestamp: 610,
        text: 'Refused attachment',
        parts: [{ text: 'Refused attachment' }, { emoji: '🚫', available: true }],
        media: { kind: 'image', name: 'refused.png', available: true } },
      // ---- receive-r proof: multi-part / multi-emoji case ----
      // Emoji live at part indices 1, 3 and 7 (available, served as artwork)
      // and index 5 (unavailable, must fall back to inline text).
      { id: multiEvent, sender: 'Fixture sender', timestamp: 620,
        text: 'Shift check cool ❤break done',
        parts: [
          { text: 'Shift ' }, { emoji: '🎉', available: true },
          { text: 'check ' }, { emoji: '🔧', available: true },
          { text: 'cool ' }, { emoji: '❤', available: false },
          { text: 'break ' }, { emoji: '☕', available: true },
          { text: 'done' },
        ] },
      // ---- end receive-r proof messages ----
    ], next: null } };
    if (method === 'mess.relations') {
      if (input.kind === 'reactions' && input.id === room && input.event === '$helm-test' && !input.from)
        return { result: { items: reactionItems, next: null } };
      // --- BEGIN fixture thread replies: route (two stateless pages) ---
      if (input.kind === 'thread' && input.id === room && input.event === '$helm-root') {
        if (!input.from)
          return { result: { items: [threadItems[0]], next: threadPageTwo } };
        if (input.from === threadPageTwo)
          return { result: { items: [threadItems[1]], next: null } };
      }
      // --- END fixture thread replies: route ---
      return { result: { items: [], next: null } };
    }
    if (method === 'mess.media') {
      // ---- receive-r proof: media routing ----
      // Unauthorized media references are refused outright so the client's
      // graceful-degradation path is exercised on every run.
      if (input.event === deniedEvent) return { status: 403 };
      if (input.event === '$helm-photo') return { result: {
        data: solidPng([80, 120, 160], 1024), mime: 'image/png', kind: 'image', name: 'recent.png' } };
      if (input.event === multiEvent) {
        const color = multiColors[input.part];
        if (!color) return { status: 404 };
        return { result: { data: solidPng(color), mime: 'image/png',
          kind: 'image', name: 'fixture emoji' } };
      }
      // ---- end receive-r proof: media routing ----
      return { result: {
        data: stickerPng, mime: 'image/png', kind: 'sticker', name: 'fixture sticker' } };
    }
    // --- BEGIN fixture LINE packs handler (mirrors NOC mess.packs) ---
    if (method === 'mess.packs') {
      const action = input.action, targetRoom = input.id, pack = input.pack,
            asset = input.asset;
      if (autoScope ? targetRoom !== autoScope || action === 'import' : ![room, lineRoom, imessageRoom].includes(targetRoom)) return { status: 400 };
      if (action === 'list') {
        return { result: {
          packs: fixturePacks.map((row) => ({ id: row.id, kind: row.kind,
            name: row.name, imported: fixtureImported.has(row.id) })),
          available: true,
        } };
      }
      if (action === 'assets') {
        const rows = fixturePackAssets[pack];
        if (!rows) return { status: 404 };
        return { result: { assets: rows.map((row) => ({ id: row.id, name: row.name })) } };
      }
      if (action === 'media') {
        const rows = fixturePackAssets[pack];
        const hit = rows && rows.find((row) => row.id === asset);
        if (!hit) return { status: 404 };
        return { result: { data: solidPng(hit.color), mime: 'image/png',
          kind: 'sticker', name: `fixture ${asset}` } };
      }
      if (action === 'import') {
        if (!fixturePacks.some((row) => row.id === pack)) return { status: 404 };
        fixtureImported.add(pack);
        return { result: { imported: true } };
      }
      return { status: 400 };
    }
    // --- END fixture LINE packs handler ---
    try {
      if (method === 'mess.send') {
        record({kind:'send', op:input.operationId, room:input.id, text:input.text, artwork:input.artwork});
        const result = await outbox.send(input);
        // The effect and receipt survive even when the client times out waiting for the ACK.
        // The definitely-rejected case returns a canonical failed receipt, so it
        // must not be delayed past the client's 8 s timeout (send-status fixture).
        const rejected = typeof input.text === 'string' && input.text.startsWith(failPrefix);
        if (state.slowAck && !rejected) await delay(9500);
        return { result };
      }
      if (method === 'mess.sendStatus') {
        record({kind:'lookup', op:input.operationId});
        return { result: outbox.status(input.operationId) };
      }
    } catch (error) { return { status: error.status ?? 503 }; }
    return { status: 404 };
  },
};
return { hub, state, update: () => { ++revision; }, close: () => outbox.close() };
}
