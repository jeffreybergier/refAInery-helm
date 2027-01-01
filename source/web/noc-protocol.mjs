// Browser HTTP transport only. The shared HELM client owns the NOC protocol,
// parsing and projection updates. A sync stream is sampled for the same bounded
// interval as the native transport.
export async function readNoc(path, limit, copy, context, json, intent) {
  if (!context?.cacheScope || (json != null && !intent)) return { ok: false };
  if (!path.startsWith('/api/') || /[\r\n #\\]/u.test(path)) return { ok: false };
  // Both listeners advertise BUNK explicitly. Never probe when the grant is absent.
  if (path.startsWith('/api/bunk/') && context.bunk !== true) return { ok: false };
  const stream = /^\/api\/sync(?:\?|$)/u.test(path);
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), stream ? 1800 : path === '/api/mess/send-image' ? 45000 : 8000);
  let status = 0, length = 0, reader;
  try {
    const response = await fetch(path, { credentials: 'same-origin', redirect: 'error',
      cache: 'no-store', signal: controller.signal,
      ...(json != null && { method: 'POST', body: json }),
      headers: { Accept: stream ? 'text/event-stream' : 'application/json',
        ...(context && { 'X-RefAInery-Cache-Scope': context.cacheScope }),
        ...(json != null && { 'Content-Type': 'application/json', 'X-RefAInery-Request': intent }) } });
    status = response.status;
    if (!response.body || !response.ok) return { status, ok: true };
    reader = response.body.getReader();
    for (;;) {
      const { value, done } = await reader.read();
      if (done) return { status, length, ok: true };
      if (value.length > limit - length) return { status, ok: false };
      copy(value, length);
      length += value.length;
    }
  } catch {
    return { status, length, ok: stream && status === 200 && controller.signal.aborted };
  } finally {
    clearTimeout(timer);
    if (reader) void reader.cancel().catch(() => {});
  }
}
