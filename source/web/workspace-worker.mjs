import { createActions } from './noc-actions.mjs';
import { applyFloor, boundedJson, feedFrames, sessionKey } from './workspace-protocol.mjs';

let scope, database, floor, feedRequest;
let unauthorized = false, writable = false;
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

function publishFloor(next) {
  send('workspace-floor', { sessions: next.rows, requests: next.requests ?? [] });
}

function revoke() {
  unauthorized = true;
  feedRequest?.abort();
  send('revoked');
}

const workspace = createActions({ db: () => database, scope: () => unauthorized ? null : scope,
  writeEnabled: () => writable && !unauthorized, onUnauthorized: revoke });

self.onmessage = ({ data }) => {
  if (data.type === 'workspace') {
    void workspace(data).then(body => send('workspace-answer', { id: data.id, body }),
      error => send('workspace-answer', { id: data.id, error: error.message }));
    return;
  }
};

async function run() {
  database = await openCache();
  while (!unauthorized) {
    const abort = feedRequest = new AbortController();
    let timer, racing = false;
    const timeout = () => { clearTimeout(timer); timer = setTimeout(() => abort.abort(), 15_000); };
    try {
      timeout();
      const context = await fetch('/helm/context', { ...options, signal: abort.signal });
      if (context.status === 401) { revoke(); return; }
      if (!context.ok) throw new Error('NOC unavailable');
      const { cacheScope, writes } = await boundedJson(context);
      writable = writes === true;
      send('workspace-policy', { writable });
      if (typeof cacheScope !== 'string' || !sessionKey.test(cacheScope)) throw new Error('Invalid cache scope');
      if (cacheScope !== scope) {
        if (scope) { revoke(); return; }
        scope = cacheScope;
        send('scope', { scope });
      }
      const cached = await get('floor');
      if (cached && cached.cursor !== floor?.cursor) {
        floor = cached;
        publishFloor(floor);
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
          state('current');
          continue;
        }
        if (event !== 'snapshot' && event !== 'change') continue;
        if (reset && event !== 'snapshot') throw new Error('FLOOR snapshot missing');
        const next = applyFloor(floor, event, payload);
        racing = !await put('floor', next, floor?.cursor ?? null);
        if (racing) break;
        floor = next;
        reset = false;
        publishFloor(next);
      }
    } catch { /* Keep the last committed state; receipt of a frame is not a commit. */ }
    finally {
      clearTimeout(timer);
      abort.abort();
    }
    if (unauthorized) return;
    state(floor ? 'cached' : 'unavailable');
    await delay(racing ? 0 : 2000);
  }
}

void run().catch(() => state('unavailable'));
