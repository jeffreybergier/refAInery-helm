import { command, sendOperation } from './workspace-model.mjs';
import { boundedJson } from './workspace-protocol.mjs';

const reads = /^\/api\/(?:config|status|roots|requests|pi-sessions\/[a-f0-9]{64}(?:\/statistics)?|mess\/(?:conversations|history|event|relations|mail\/(?:accounts|mailboxes|list|search|read|content|thread|outbox)))$/;
const mark = /^\/api\/pi-sessions(?:\/[a-f0-9]{64})?\/read$/;
const mailInputs = new Set(['draft', 'review', 'flag', 'move']);
const prefix = 'command:';
const requestOptions = { credentials: 'same-origin', cache: 'no-store', redirect: 'error' };

export function createActions({ db, scope, writeEnabled, onUnauthorized }) {
  function transaction(mode, run) {
    return new Promise((resolve, reject) => {
      const tx = db().transaction('projection', mode, { durability: 'strict' });
      let result;
      run(tx.objectStore('projection'), value => { result = value; });
      tx.oncomplete = () => resolve(result);
      tx.onabort = () => reject(tx.error ?? new Error('Browser transaction aborted'));
    });
  }
  const load = key => transaction('readonly', (store, result) => {
    const get = store.get(key); get.onsuccess = () => result(get.result);
  });
  const save = (key, value) => transaction('readwrite', store => { if (value) store.put(value, key); else store.delete(key); });
  const pending = active => transaction('readonly', (store, result) => {
    const get = store.getAll(IDBKeyRange.bound([active, prefix], [active, prefix + '\uffff']));
    get.onsuccess = () => result(get.result.filter(row => row.state === 'unknown' || row.state === 'pending'));
  });
  async function request(active, path, options) {
    const response = await fetch(path, { ...requestOptions, ...options,
      headers: { ...options.headers, 'X-RefAInery-Cache-Scope': active }, signal: AbortSignal.timeout(30_000) });
    if (response.status === 401) onUnauthorized();
    let body;
    if (response.headers.get('content-type')?.startsWith('application/json')) body = await boundedJson(response);
    else await response.body?.cancel();
    return { status: response.status, body };
  }
  async function resource(data, active) {
    if (typeof data.path !== 'string' || !data.path.startsWith('/api/')) throw new Error('Unsupported resource');
    const url = new URL(data.path, self.location.origin);
    if (url.origin !== self.location.origin || url.hash) throw new Error('Unsupported resource');
    if (!data.intent && reads.test(url.pathname)) return await request(active, url.pathname + url.search, { method: 'GET' });
    if (!writeEnabled() || active !== scope() || url.search) throw new Error('Writes are not enabled on this preview.');
    if (!(mark.test(url.pathname) && data.intent === 'read') &&
        !(url.pathname === '/api/mess/mail' && data.intent === 'mess-mail' && mailInputs.has(data.body?.action))) {
      throw new Error('Unsupported action');
    }
    return await request(active, url.pathname, { method: 'POST', headers: { 'Content-Type': 'application/json',
      'X-RefAInery-Request': data.intent }, body: JSON.stringify(data.body ?? {}) });
  }
  return async data => {
    const active = scope();
    if (!active || !db()) throw new Error('NOC sign-in is required.');
    if (data.mode === 'resource') return resource(data, active);
    if (data.mode === 'pending') return { rows: await pending(active) };
    if (!writeEnabled()) throw new Error('Writes are not enabled on this preview.');
    if (!self.navigator.locks) throw new Error('This browser cannot safely coordinate writes across tabs.');
    const proposed = data.mode === 'send' ? command(data.action, data.input, `${Date.now()}-${crypto.randomUUID()}`) : null;
    const slot = proposed?.slot ?? data.slot;
    if (typeof slot !== 'string' || !slot || slot.length > 1024) throw new Error('Invalid saved action');
    const key = [active, prefix + slot];
    return await self.navigator.locks.request(key.join(':'), { ifAvailable: true }, async lock => {
      if (!lock) throw new Error('That action is in progress in another tab.');
      if (active !== scope() || !writeEnabled()) throw new Error('NOC sign-in is required.');
      const saved = await load(key);
      if (data.mode === 'dismiss') {
        if (saved && !saved.operation.retry) await save(key, null);
        return { state: 'dismissed' };
      }
      if (proposed && saved) throw new Error('Resolve the saved outcome before starting this action again.');
      const operation = proposed ?? saved?.operation;
      if (!operation) throw new Error('No saved operation');
      if (!proposed && (data.mode !== 'retry' || !operation.retry)) throw new Error('This operation cannot be retried.');
      // Persist even for non-idempotent operations: a reload must not replace
      // an uncertain command with another one. No retry is sent implicitly.
      await save(key, { state: 'pending', operation });
      if (active !== scope() || !writeEnabled()) return { state: 'unknown' };
      const result = await sendOperation(operation, (path, options) => request(active, path, options), { retrying: !proposed });
      await save(key, result.state === 'unknown' ? { state: 'unknown', operation } : null);
      return result;
    });
  };
}
