// Browser HTTP transport only. The shared HELM client owns the NOC protocol,
// parsing and projection updates. Keep deadline budgets aligned with native.
export const requestTimeout = 30000;

// Called synchronously on the UI thread. Never give a shared WASM buffer
// directly to Blob or expose the authenticated mail URL to the download UI.
export function downloadAttachment(name, bytes, confirmed, env = globalThis) {
  if (!confirmed && !env.navigator.userActivation?.isActive) return 'confirm';
  if (env.navigator.userActivation?.isActive === false) return 'failed';
  let url;
  try {
    const link = env.document.createElement('a');
    const blob = new Blob([new Uint8Array(bytes)], { type: 'application/octet-stream' });
    url = env.URL.createObjectURL(blob);
    link.download = name;
    link.href = url;
    link.click();
    // Let the browser consume the URL asynchronously before releasing it.
    env.setTimeout(() => env.URL.revokeObjectURL(url), 60000);
    return 'started';
  } catch {
    if (url) env.URL.revokeObjectURL(url);
    return 'failed';
  }
}
export async function readNoc(path, limit, copy, context, json, intent) {
  if (!context?.cacheScope || (json != null && !intent)) return { ok: false };
  if (!path.startsWith('/api/') || /[\r\n #\\]/u.test(path)) return { ok: false };
  // Both listeners advertise BUNK explicitly. Never probe when the grant is absent.
  if (path.startsWith('/api/bunk/') && context.bunk !== true) return { ok: false };
  const stream = /^\/api\/sync(?:\?|$)/u.test(path);
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), path === '/api/mess/send-image' ? 45000 : requestTimeout);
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
    return { status, length, ok: false };
  } finally {
    clearTimeout(timer);
    if (reader) void reader.cancel().catch(() => {});
  }
}
