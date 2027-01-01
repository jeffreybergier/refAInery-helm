import { requestTimeout } from './noc-protocol.mjs';

// @relation(RF-SW-MEDIA-HELM-010, scope=range_start, role=Implementation)
const fields = [['Content-Range', 96], ['ETag', 132], ['Content-Type', 128], ['Content-Length', 32]];
const encoder = new TextEncoder();

export async function readMedia(path, range, ifRange, limit, context, signal, fetcher = fetch) {
  if (!context?.cacheScope || !path.startsWith('/api/') || /[\r\n #\\]/u.test(path) ||
      !new URL(path, 'https://helm.invalid').pathname.startsWith('/api/'))
    throw new Error('Invalid media request');
  signal?.throwIfAborted();
  const controller = new AbortController();
  const abort = () => controller.abort();
  signal?.addEventListener('abort', abort, {once: true});
  const timer = setTimeout(abort, requestTimeout);
  let reader;
  try {
    const response = await fetcher(path, {
      method: 'GET', credentials: 'same-origin', redirect: 'error', cache: 'no-store',
      signal: controller.signal,
      headers: {'X-RefAInery-Cache-Scope': context.cacheScope,
        ...(range != null && {Range: range}), ...(ifRange != null && {'If-Range': ifRange})},
    });
    controller.signal.throwIfAborted();
    reader = response.body?.getReader();
    const headers = fields.map(([name, capacity]) => {
      const value = response.headers.get(name) ?? '';
      // Fetch folds duplicates into comma-separated values. Reject ambiguous
      // singletons; an opaque ETag can contain commas inside one quoted tag.
      if (encoder.encode(value).length >= capacity ||
          (value.includes(',') && !(name === 'ETag' && /^(?:W\/)?"[^"]*"$/u.test(value))))
        throw new Error('Ambiguous or oversized media header');
      return value;
    });
    const chunks = [];
    let length = 0;
    if (reader) for (;;) {
      const {value, done} = await reader.read();
      controller.signal.throwIfAborted();
      if (done) break;
      if (value.length > limit - length) throw new Error('Media response too large');
      chunks.push(value);
      length += value.length;
    }
    const body = new Uint8Array(length);
    let offset = 0;
    for (const chunk of chunks) { body.set(chunk, offset); offset += chunk.length; }
    return {status: response.status, headers, body};
  } finally {
    clearTimeout(timer);
    signal?.removeEventListener('abort', abort);
    // Abort unfinished reads; there is no remaining callback to a mailbox.
    abort();
    if (reader) void reader.cancel().catch(() => {});
  }
}

export async function mediaRequest(module, path, range, ifRange, limit, mailbox, staging, response) {
  const slot = mailbox >>> 2;
  const controller = new AbortController();
  const cancelled = () => !!Atomics.load(module.HEAP32, slot + 1);
  const check = () => { if (cancelled() || module.nocRevoked) controller.abort(); };
  const timer = setInterval(check, 25);
  try {
    check();
    // React to authorization failure even if its error body is too large.
    const authorizedFetch = async (...args) => {
      const reply = await fetch(...args);
      if (reply.status === 401) {
        module.nocUnauthorized();
        check();
      }
      return reply;
    };
    const result = await readMedia(path, range, ifRange, limit, module.nocContext,
      controller.signal, authorizedFetch);
    check();
    if (controller.signal.aborted) return;
    const heap = module.HEAPU8;
    heap.set(result.body, staging);
    let field = response + 8;
    for (const [i, [, capacity]] of fields.entries()) {
      heap.set(encoder.encode(result.headers[i]), field);
      field += capacity;
    }
    module.HEAP32[response >>> 2] = result.status;
    module.HEAP32[(response >>> 2) + 1] = result.body.length;
    module.HEAP32[slot + 2] = 1;
  } catch { /* transport failure; leave caller's output unchanged */ }
  finally {
    clearInterval(timer);
    Atomics.store(module.HEAP32, slot, 1);
    Atomics.notify(module.HEAP32, slot);
  }
}
// @relation(RF-SW-MEDIA-HELM-010, scope=range_end)
