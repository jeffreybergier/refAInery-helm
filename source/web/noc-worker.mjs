import { createActions } from './noc-actions.mjs';
import { applyFloor, boundedJson, feedFrames, mergeTranscript, sessionKey, transcriptRows } from './noc-protocol.mjs';

let scope, database, floor, detail, selected = '', detailRequest, feedRequest;
let connected = false, selection = 0, unauthorized = false, writable = false;
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));
const options = { credentials: 'same-origin', cache: 'no-store', redirect: 'error' };
const scoped = signal => ({ ...options, signal, headers: { 'X-RefAInery-Cache-Scope': scope } });
const send = (type, fields = {}) => postMessage({ type, ...fields });
const state = status => send('state', { status });

function openCache() {
  return new Promise((resolve, reject) => {
    const request = indexedDB.open('refainery-helm-noc-v2', 1);
    request.onupgradeneeded = () => request.result.createObjectStore('projection');
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
    request.onblocked = () => reject(new Error('Cache upgrade blocked'));
  });
}

function get(key) {
  return new Promise((resolve, reject) => {
    const request = database.transaction('projection').objectStore('projection').get([scope, key]);
    request.onsuccess = () => resolve(request.result ?? null);
    request.onerror = () => reject(request.error);
  });
}

// A newer write in another tab must not be replaced by a stale replay. Both
// rows and their cursor become visible only after the transaction completes.
function put(key, value, previous) {
  return new Promise((resolve, reject) => {
    const tx = database.transaction('projection', 'readwrite', { durability: 'strict' });
    const store = tx.objectStore('projection'), id = [scope, key];
    let committed = true;
    if (previous !== undefined) {
      const request = store.get(id);
      request.onsuccess = () => {
        if ((request.result?.cursor ?? null) === previous) store.put(value, id);
        else committed = false;
      };
    } else store.put(value, id);
    tx.oncomplete = () => resolve(committed);
    tx.onabort = () => reject(tx.error ?? new Error('Cache transaction aborted'));
  });
}

function publishFloor(next, previous) {
  send('workspace-floor', { sessions: next.rows, requests: next.requests ?? [] });
  if (!previous) send('floor', { replace: true, rows: next.rows, remove: [] });
  else {
    const old = new Map(previous.rows.map(row => [row.key, row]));
    const rows = next.rows.filter(row => {
      const oldRow = old.get(row.key);
      old.delete(row.key);
      return !oldRow || oldRow.title !== row.title || oldRow.modified !== row.modified;
    });
    if (rows.length || old.size) send('floor', { replace: false, rows, remove: [...old.keys()] });
  }
}

function publishDetail(value, prepended = 0, previous = null) {
  const old = new Map(previous?.rows.map(row => [row.id, row]));
  const additions = value.rows.filter(row => {
    const prior = old.get(row.id);
    old.delete(row.id);
    return !prior || prior.name !== row.name || prior.line !== row.line || prior.text !== row.text;
  });
  const replace = !previous || old.size > 0;
  send('detail', { key: value.key, rows: replace ? value.rows : additions, replace,
    older: Boolean(value.nextOffset), prepended });
}

function clearView() {
  connected = false;
  detailRequest?.abort();
  selected = '';
  ++selection;
  detail = floor = null;
  send('revoked');
}

function revoke() {
  unauthorized = true;
  feedRequest?.abort();
  clearView();
}

function refreshDetail(older = false) {
  if (!selected || !connected || (older && (!detail?.nextOffset || detailRequest))) return;
  if (detailRequest) detailRequest.abort();
  const controller = new AbortController(), generation = selection;
  detailRequest = controller;
  const timer = setTimeout(() => controller.abort(), 10_000);
  const key = selected, prior = detail;
  void (async () => {
    const query = new URLSearchParams({ tier: '2', order: 'desc', errors: '0', format: 'text' });
    async function read() {
      const response = await fetch(`/api/pi-sessions/${key}?${query}`, scoped(controller.signal));
      if (response.status === 401) revoke();
      if (!response.ok) throw new Error('Detail unavailable');
      const doc = await boundedJson(response);
      return { page: transcriptRows(doc), reset: doc.reset === true, more: doc.deltaMore === true };
    }
    let next, prepend = 0;
    if (older) {
      query.set('offset', prior.nextOffset);
      const { page } = await read();
      if (page.cursor !== prior.cursor) {
        query.delete('offset');
        next = (await read()).page;
      } else {
        if (page.nextOffset !== null && page.nextOffset <= prior.nextOffset) throw new Error('Transcript offset did not advance');
        next = mergeTranscript(prior, page, 'older');
        prepend = next.rows.length - prior.rows.length;
      }
    } else if (prior) {
      next = prior;
      for (let i = 0; i < 32; i++) {
        query.set('after', next.cursor);
        const { page, reset, more } = await read();
        if (more && page.cursor === next.cursor) throw new Error('Transcript cursor did not advance');
        if (reset || page.cursor !== next.cursor || page.rows.length) next = mergeTranscript(next, page, reset ? 'reset' : 'delta');
        if (reset || !more) break;
        if (i === 31) throw new Error('Transcript catch-up exceeded its batch budget');
      }
    } else next = (await read()).page;
    // This increment retains just the selected transcript, bounded even if
    // paging a very long run. Nothing in the browser cache is a source of truth.
    if (next.rows.length >= 2048) {
      prepend = Math.min(prepend, Math.max(0, 2048 - (prior?.rows.length ?? 2048)));
      next = { ...next, rows: next.rows.slice(0, 2048), nextOffset: null };
    }
    if (controller.signal.aborted || generation !== selection || !connected) return;
    const value = { ...next, key };
    await put('detail', value);
    if (controller.signal.aborted || generation !== selection || !connected) return;
    detail = value;
    if (next !== prior) publishDetail(value, prepend, prior);
    send('detail-state', { key, current: true });
  })().catch(() => {
    if (!controller.signal.aborted && generation === selection) send('detail-state', { key, current: false });
  }).finally(() => {
    clearTimeout(timer);
    if (detailRequest === controller) detailRequest = undefined;
  });
}

const workspace = createActions({ db: () => database, scope: () => unauthorized ? null : scope,
  writeEnabled: () => writable && !unauthorized, onUnauthorized: revoke });

self.onmessage = ({ data }) => {
  if (data.type === 'workspace') {
    void workspace(data).then(body => send('workspace-answer', { id: data.id, body }),
      error => send('workspace-answer', { id: data.id, error: error.message }));
    return;
  }
  if (data.type === 'older' && data.key === selected) { refreshDetail(true); return; }
  if (unauthorized || data.type !== 'select' || typeof data.key !== 'string' || (data.key !== '' && !sessionKey.test(data.key))) return;
  detailRequest?.abort();
  selected = data.key;
  detail = null;
  const generation = ++selection;
  if (!selected || !scope || !database) return;
  void get('detail').then(saved => {
    if (generation !== selection) return;
    if (saved?.key === selected && !detail) { detail = saved; publishDetail(saved); }
    if (!detailRequest || detailRequest.signal.aborted) refreshDetail();
  }).catch(() => { if (generation === selection) refreshDetail(); });
};

async function run() {
  database = await openCache();
  while (!unauthorized) {
    const abort = feedRequest = new AbortController();
    let timer, racing = false;
    const timeout = () => { clearTimeout(timer); timer = setTimeout(() => abort.abort(), 15_000); };
    try {
      timeout();
      const context = await fetch('/foundry/context', { ...options, signal: abort.signal });
      if (context.status === 401) { revoke(); return; }
      if (!context.ok) throw new Error('NOC unavailable');
      const { cacheScope, writes } = await boundedJson(context);
      writable = writes === true;
      send('workspace-policy', { writable });
      if (typeof cacheScope !== 'string' || !sessionKey.test(cacheScope)) throw new Error('Invalid cache scope');
      if (cacheScope !== scope) {
        if (scope) clearView();
        scope = cacheScope;
        send('scope', { scope });
      }
      const cached = await get('floor');
      if (cached && cached.cursor !== floor?.cursor) {
        floor = cached;
        publishFloor(floor, null);
        state('cached');
      }
      const query = new URLSearchParams({ ready: '1' });
      if (floor) query.set('cursor', floor.cursor);
      const feed = await fetch(`/api/sync?${query}`, scoped(abort.signal));
      if (feed.status === 401) { revoke(); return; }
      if (!feed.ok || !feed.body || !feed.headers.get('content-type')?.startsWith('text/event-stream')) {
        throw new Error('FLOOR unavailable');
      }
      // Reset the watchdog on transport traffic (including NOC heartbeats).
      const input = feed.body.pipeThrough(new TransformStream({ transform(chunk, target) { timeout(); target.enqueue(chunk); } }));
      let reset = false;
      for await (const [event, payload] of feedFrames(input)) {
        if (event === 'reset') { reset = true; continue; }
        if (event === 'ready') {
          if (reset || !floor || payload.cursor !== floor.cursor) throw new Error('FLOOR replay incomplete');
          connected = true;
          state('current');
          refreshDetail();
          continue;
        }
        if (event !== 'snapshot' && event !== 'change') continue;
        if (reset && event !== 'snapshot') throw new Error('FLOOR snapshot missing');
        const next = applyFloor(floor, event, payload);
        racing = !await put('floor', next, floor?.cursor ?? null);
        if (racing) break;
        const previous = floor;
        floor = next;
        reset = false;
        publishFloor(next, event === 'snapshot' ? null : previous);
        if (connected && selected && (event === 'snapshot' || payload.upserts.some(row => row.session.key === selected) ||
            payload.removals.includes(selected))) refreshDetail();
      }
    } catch { /* Keep the last committed state; receipt of a frame is not a commit. */ }
    finally {
      connected = false;
      detailRequest?.abort();
      clearTimeout(timer);
      abort.abort();
    }
    if (unauthorized) return;
    state(floor ? 'cached' : 'unavailable');
    await delay(racing ? 0 : 2000);
  }
}

void run().catch(() => state('unavailable'));
