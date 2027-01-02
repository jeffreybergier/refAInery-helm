// Run with: node --test source/tests/browser-mess.test.mjs (requires built WASM and pw).
// This fixture serves synthetic data only. It never calls deployed NOC or providers.
import assert from 'node:assert/strict';
import test from 'node:test';
import { execFile } from 'node:child_process';
import { randomBytes, randomUUID } from 'node:crypto';
import { cp, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { registerHooks } from 'node:module';
import { once } from 'node:events';
import { createServer } from 'node:http';
import { homedir, tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { promisify } from 'node:util';
import { createPatStore } from '../../../refAInery-noc/source/pats.js';
import { messageDocument, reading } from '../../scripts/synthetic-hub.mjs';

const pw = async (...args) => JSON.parse((await promisify(execFile)(join(homedir(), '.local/bin/pw'), args,
  { timeout: 15_000 })).stdout);
const pat = `rfn_${randomBytes(32).toString('hex')}`;

// Cookies are host-scoped, not port-scoped. Keep the protected test from
// replacing a real localhost NOC login in pw's persistent browser profile.
const webModule = new URL('../../../refAInery-noc/source/web.js',import.meta.url).href;
const cookieName = 'rfntest_'+randomUUID().replaceAll('-','');
const hook = registerHooks({load(url,context,next) {
  const loaded = next(url,context);
  if (url!==webModule) return loaded;
  const source = Buffer.from(loaded.source).toString();
  assert.equal(source.match(/\brfn_session\b/g)?.length,2,'review fixture cookie isolation after NOC changes');
  return {...loaded,source:source.replaceAll('rfn_session',cookieName)};
}});
const {listenForWebListeners} = await import(webModule).finally(()=>hook.deregister());
const room = '!helm-browser:fixture.test';
const key = '2'.repeat(64);
const artwork = 'iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAEklEQVR4nGO41mn3HxkzkC4AAIqPKcESHzPmAAAAAElFTkSuQmCC';

async function waitFor(predicate, description) {
  for (let i = 0; i < 75; i++) {
    if (await predicate()) return;
    await delay(200);
  }
  assert.fail(description);
}

for (const trustedLocal of [true, false]) test(`the shared SDL client opens MESS and FLOOR on ${trustedLocal ? 'trusted-local' : 'PAT-protected'} NOC`,
  { timeout: 60_000 }, async t => {
  const seen = { images: [], sent: [], list: 0, history: [], media: [], stats: 0, tiers: [] };
  let tokenValid = true, cachedOnly = false, reconciled = false;
  const pats = createPatStore(() => tokenValid ? [pat] : []);
  await pats.refresh();
  t.after(pats.close);
  const hub = {
    floorConnected: () => true,
    call: async (method, input) => {
      if (method === 'floor.sessionOperation' && input.key === key) {
        if (input.op === 'statistics') {
          seen.stats++;
          return { result: { usage: { records: 42 }, spanMs: 123, extra: 'x'.repeat(70000) } };
        }
        if (input.op === 'detail') {
          const query = new URLSearchParams(input.query);
          const tier = query.get('tier');
          seen.tiers.push(tier);
          return { result: { cursor: `tier-${tier}`, entries: query.has('after') ? [] : [
            { line: 1, title: 'User', body: [{ format: 'document', document: reading('Hello') }] },
          ] } };
        }
      }
      return method === 'floor.sessionSnapshot' ? { result: { rows: [{ revision: '1', session: {
      title: 'Fixture FLOOR', key, modified: 41,
      managed: { isRoot: true, kind: 'root', requestId: 'request-sdl', agentId: 'agent-001' },
    } }], requests: [] } } : { status: 404 };
    },
    onMessChange: () => () => {},
    async callModule(role, method, params) {
      assert.equal(role, 'mess');
      if (method === 'mess.conversations') {
        seen.list++;
        if (cachedOnly) return {status: 503};
        return { result: { conversations: [{ id: room, title: 'Fixture MESS', timestamp: 1_750_000_000_000,
          provider: 'matrix', account: 'fixture', sendText: true, sendImage: true }], next: null } };
      }
      if (method === 'mess.history') {
        seen.history.push(params.id);
        if (cachedOnly) return {status: 503};
        return { result: { messages: [messageDocument({ id: '$welcome', sender: 'Fixture correspondent',
          timestamp: 1_750_000_000_000, text: 'Shared MESS history',
          media: { kind: 'image', name: 'photo.png', available: true },
          parts: [{ text: 'Shared MESS ' }, { emoji: '🎉', available: true }, { text: 'history' }],
        })], next: null } };
      }
      if (method === 'mess.sendImage') {
        seen.images.push(params);
        return {result: {status: 'matrix-accepted', operationId: params.operationId, id: room, eventId: '$photo'}};
      }
      if (method === 'mess.send') {
        seen.sent.push(params);
        if (trustedLocal) return {status: 503}; // lost acknowledgement
        return { result: { status: 'matrix-accepted', operationId: params.operationId, id: room, eventId: '$sent' } };
      }
      if (method === 'mess.sendStatus') {
        assert.equal(params.operationId, seen.sent[0].operationId);
        reconciled = true;
        return {result: {status: 'matrix-accepted', operationId: params.operationId, id: room, eventId: '$sent'}};
      }
      if (method === 'mess.media') {
        assert.equal(params.rendition,'helm-v1');
        seen.media.push([params.id, params.event, params.part]);
        return { result: { data: artwork, mime: 'image/png', kind: params.part == null ? 'image' : 'sticker', name: 'fixture artwork' } };
      }
      return { status: 404 };
    },
  };
  // Exercise the non-instrumented preview, without requesting persistent
  // storage for the temporary origin or editing the existing bundle.
  const helmDirectory = await mkdtemp(join(tmpdir(),'helm-listener-'));
  t.after(()=>rm(helmDirectory,{recursive:true,force:true}));
  await cp(resolve(import.meta.dirname,'../../build/wasm-preview'),helmDirectory,{recursive:true});
  const storage = join(helmDirectory,'noc-storage.mjs');
  await writeFile(storage,(await readFile(storage,'utf8'))
    .replace('navigator.storage?.persist?.().catch(() => {});',''));
  // Synthetic OS events only. Exercise a cancel followed by a slow chooser
  // result arriving after the window regains focus. This still uses the real
  // trusted gesture, decoder, SQLite replica and transport.
  const boot = join(helmDirectory,'boot.js');
  await writeFile(boot,(await readFile(boot,'utf8'))+`
    HTMLInputElement.prototype.showPicker = function () {
      if (!navigator.userActivation.isActive || this.multiple || this.type !== 'file') throw Error();
      if (!document.body.dataset.photoChosen) {
        setTimeout(() => {
          this.dispatchEvent(new Event('cancel'));
          document.body.dataset.photoChosen = 'cancelled';
        }, 0);
        return;
      }
      window.dispatchEvent(new Event('focus'));
      setTimeout(() => {
        const data = new DataTransfer();
        data.items.add(new File([Uint8Array.from(atob('${artwork}'), c=>c.charCodeAt(0))], 'fixture.png', {type:'image/png'}));
        this.files = data.files;
        this.dispatchEvent(new Event('change'));
        document.body.dataset.photoChosen = 'selected';
      }, 800);
    };`);
  const listeners = await listenForWebListeners({ port: 0, localPort: 0, hub, pats, helmDirectory });
  t.after(listeners.close);
  const origin = `http://localhost:${listeners.web.port}`;
  assert.equal((await fetch(`${origin}/api/context`)).status, 401);
  let target = `http://127.0.0.1:${listeners.local.port}/`;
  if (!trustedLocal) {
    // Obtain a real NOC session with the synthetic PAT, without typing a
    // token in Chromium. The throwaway bootstrap server issues the cookie.
    const login = await fetch(`${origin}/`, { method: 'POST', redirect: 'manual',
      headers: { Origin: origin, 'Content-Type': 'application/x-www-form-urlencoded' },
      body: new URLSearchParams({ pat }) });
    assert.equal(login.status, 303);
    const cookie = login.headers.get('set-cookie');
    assert.ok(cookie?.startsWith(cookieName+'='),'refusing to set a non-isolated cookie in pw');
    const bootstrap = createServer((req, res) => {
      res.writeHead(303, { Location: `${origin}/`, 'Set-Cookie': cookie }).end();
    });
    bootstrap.listen(0, '127.0.0.1');
    await once(bootstrap, 'listening');
    t.after(() => bootstrap.close());
    target = `http://localhost:${bootstrap.address().port}`;
  }
  const tab = String((await pw('open', target)).tabId);
  t.after(() => pw('close', tab).catch(() => {}));
  await waitFor(() => seen.list > 0, 'HELM did not request MESS conversations from NOC');
  // A click at the canvas center can activate a module on the home screen.
  const focus = () => pw('evaljs', tab, '(document.querySelector("canvas").focus(), true)');
  await focus();
  await pw('press', tab, '1');
  await waitFor(async () => (await pw('evaljs', tab, '({ title: document.title })')).title === 'MESS', 'SDL did not open MESS');
  await pw('press', tab, 'Enter');
  await waitFor(async () => (await pw('evaljs', tab, '({ title: document.title })')).title === 'All Chats', 'SDL did not open All Chats');
  await pw('press', tab, 'Enter');
  await waitFor(() => seen.history.includes(room), 'opening the SDL row did not request matching MESS history');
  await waitFor(async () => (await pw('evaljs', tab, '({ title: document.title })')).title === 'Fixture MESS', 'SDL did not open the real row');
  const address = async () => (await pw('evaljs',tab,'({url:location.href})')).url;
  const copied = await address();
  assert.equal(new URL(copied).hash, '#/mess/chats/~'+Buffer.from(room).toString('base64url'));
  assert.ok(!copied.includes('%'));
  await waitFor(() => seen.media.some(([id, event, part]) => id === room && event === '$welcome' && part == null),
    'the shared visual pipeline did not request the photo');
  await waitFor(() => seen.media.some(([, , part]) => Number(part) === 1), 'inline emoji not fetched');
  const titleIs = async title => (await pw('evaljs', tab, '({ title: document.title })')).title === title;
  // @relation(RF-SWT-HELM-030, scope=line, role=Test)
  const lastAction = async () => { await pw('press',tab,'Shift+Tab'); await pw('press',tab,'Enter'); };
  const chooserResult = async result => (await pw('evaljs',tab,'({state:document.body.dataset.photoChosen})')).state === result;
  await lastAction();
  await waitFor(()=>chooserResult('cancelled'), 'no trusted photo gesture');
  await lastAction();
  await waitFor(()=>chooserResult('selected'), 'cancel left the composer stuck');
  await delay(1000);
  assert.equal(seen.images.length,0);
  cachedOnly=true;
  const beforePhotoReload=seen.list;
  await pw('goto',tab,'about:blank'); await pw('goto',tab,new URL(copied).origin+'/');
  await waitFor(()=>seen.list>beforePhotoReload,'photo reload started');
  await focus(); await pw('press',tab,'1');
  await waitFor(()=>titleIs('MESS'),'cached MESS');
  await pw('press',tab,'Enter'); await waitFor(()=>titleIs('All Chats'),'cached chats');
  await pw('press',tab,'Enter'); await waitFor(()=>titleIs('Fixture MESS'),'photo draft reload');
  await delay(500); await lastAction();
  await delay(1000);
  assert.equal(seen.images.length,0,'no image dispatch without a fresh grant');
  cachedOnly=false;
  await waitFor(()=>seen.images.length,'photo not queued after reload');
  assert.deepEqual(seen.images.map(p=>[p.id,p.image]),[[room,artwork]]);
  assert.equal(seen.sent.length,0);
  // Tab activates the editor on the next SDL frame. Do not send keystrokes
  // to the canvas, or read selectionStart, before the input adapter owns focus.
  const openEditor = async () => {
    await pw('press', tab, 'Tab');
    await waitFor(async () => (await pw('evaljs', tab, '({ active: document.activeElement.tagName })')).active === 'TEXTAREA', 'no input adapter');
  };
  await openEditor();
  for (const key of ['h', 'i']) await pw('press', tab, key);
  const editor = () => pw('evaljs', tab, `(() => {
    const f = document.activeElement;
    return {value: f.value, selected: f.value.slice(f.selectionStart, f.selectionEnd),
      visible: getComputedStyle(f).opacity === '1' && f.clientWidth > 100,
      width: f.clientWidth, height: f.clientHeight, scrollable: f.scrollHeight > f.clientHeight};
  })()`);
  assert.equal((await editor()).value, 'hi');
  const compact = await editor();
  assert.ok(compact.visible);
  await pw('press', tab, 'Shift+ArrowLeft');
  assert.equal((await editor()).selected, 'i');
  for (const key of ['ArrowRight', 'Enter', 'a', 'Enter', 'b', 'Enter', 'c']) await pw('press', tab, key);
  await waitFor(async () => {
    const expanded = await editor();
    return expanded.width > compact.width + 60 && expanded.height > compact.height + 60;
  }, 'the multiline composer did not reclaim the button row');
  for (const key of ['Enter', 'd', 'Enter', 'e', 'ArrowUp', 'Shift+Home']) await pw('press', tab, key);
  assert.equal((await editor()).selected, 'd');
  assert.ok((await editor()).scrollable);
  assert.equal(seen.sent.length, 0);
  await pw('press', tab, 'Control+a');
  await pw('evaljs', tab, `(() => {
    const field = document.activeElement;
    const ime = (type, data) => field.dispatchEvent(new CompositionEvent(type, {data, bubbles: true}));
    ime('compositionstart', ''); ime('compositionupdate', 'か'); ime('compositionend', '');
    document.execCommand('insertText', false, 'hi');
    ime('compositionstart', ''); ime('compositionupdate', 'ゆき');
    field.setRangeText('雪', field.selectionStart, field.selectionEnd, 'end');
    ime('compositionend', '雪');
    document.execCommand('insertText', false, '日本語');
    return {ok: true};
  })()`);
  assert.equal((await editor()).value, 'hi雪日本語');
  await delay(750);
  cachedOnly = true;
  const before = seen.list;
  await pw('goto', tab, `${trustedLocal ? `http://127.0.0.1:${listeners.local.port}` : origin}/`);
  await waitFor(() => seen.list > before, 'client did not reconnect after reload');
  await focus();
  await pw('press', tab, '1');
  await waitFor(() => titleIs('MESS'), 'cached list unavailable');
  await pw('press', tab, 'Enter');
  await waitFor(() => titleIs('All Chats'), 'cached All Chats unavailable');
  await pw('press', tab, 'Enter');
  await waitFor(() => titleIs('Fixture MESS'), 'cached thread unavailable');
  cachedOnly = false;
  await openEditor();
  await waitFor(async () => (await editor()).value === 'hi雪日本語', 'draft not restored in textarea');
  await pw('press', tab, trustedLocal ? 'Control+Enter' : 'Meta+Enter');
  await waitFor(() => seen.sent.length, 'the restored draft did not send');
  assert.deepEqual(seen.sent.map(p => [p.id, p.text]), [[room, 'hi雪日本語']]);
  if (trustedLocal) {
    await pw('goto', tab, `http://127.0.0.1:${listeners.local.port}/`);
    await waitFor(() => reconciled, 'lost ACK was not reconciled after reload');
    assert.equal(seen.sent.length, 1);
    await focus();
  } else {
    await pw('press', tab, 'Escape');
    await waitFor(() => titleIs('All Chats'), 'SDL did not return to conversations');
    await pw('press', tab, 'Escape');
    await waitFor(() => titleIs('MESS'), 'SDL did not return to MESS');
    await pw('press', tab, 'Escape');
  }
  await waitFor(() => titleIs('refAInery'), 'SDL did not return home');
  await pw('press', tab, '2');
  await waitFor(() => titleIs('FLOOR'), 'SDL did not open FLOOR');
  // At phone width y=110 hits both the second collection row (104–164)
  // and the fourth tier (80–116) in detail. Enter only opens row one.
  await pw('evaljs',tab,`(() => {
    const host=document.querySelector('canvas').parentElement;
    const aim=document.createElement('div'); aim.id='floor-aim';
    Object.assign(aim.style,{position:'absolute',left:'327px',top:'109px',width:'2px',height:'2px'});
    Object.assign(host.style,{position:'fixed',left:'0',top:'0',width:'375px',height:'640px'});
    host.before(aim); aim.append(host); return true;
  })()`);
  await delay(500);
  await pw('click',tab,'--selector','#floor-aim');
  await waitFor(async () => new URL(await address()).hash==='#/floor?scope=managed','missing collection URL');
  await delay(500); // Both lists retain the FLOOR window title during the push.
  await pw('press', tab, 'Enter');
  await waitFor(() => titleIs('Fixture FLOOR'), 'SDL did not open the managed session');
  await waitFor(() => seen.tiers.includes('2'), 'missing default conversation tier');
  await pw('press', tab, 's');
  await waitFor(() => seen.stats > 0, 'Stats did not reach NOC');
  await delay(500); // Let the dashboard's entrance complete before dismissing.
  await pw('press', tab, 'Escape');
  // Non-instrumented builds have no frame probe. The dashboard retains
  // keyboard ownership through its 340 ms exit; don't send through it.
  await delay(500);
  // Managed FLOOR exposes the four tier chips directly, not a T menu.
  await pw('click',tab,'--selector','#floor-aim');
  await waitFor(() => seen.tiers.includes('4'), 'Thinking tier was not fetched');
  // Reopen the actual address in a new document, without the system-test
  // input adapter or per-tab cache override. No implicit send or receipt.
  const goal=await address();
  assert.equal(new URL(goal).hash,'#/floor/jobs/request-sdl?scope=managed');
  await pw('goto',tab,'about:blank');
  await pw('goto',tab,goal);
  await waitFor(() => titleIs('Fixture FLOOR'),'the scoped job did not reopen');
  await pw('press',tab,'Escape');
  await waitFor(async () => new URL(await address()).hash==='#/floor?scope=managed','lost parent collection');
  await pw('goto',tab,'about:blank');
  await pw('goto',tab,copied);
  await waitFor(() => titleIs('Fixture MESS'), 'the copied room URL did not reopen');
  assert.equal(await address(),copied);
  assert.equal(seen.sent.length,1);
  if (!trustedLocal) {
    tokenValid = false;
    await pats.refresh();
    await waitFor(async () => (await pw('evaljs', tab, '({ hidden: document.querySelector("canvas").hidden })')).hidden,
      'the protected client did not hide data after PAT revocation');
  }
});
