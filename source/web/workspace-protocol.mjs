const wireLimit = 8 * 1024 * 1024;
export const sessionKey = /^[a-f0-9]{64}$/;
const cursorPattern = /^([a-f0-9-]{36}):(\d{1,15})$/;

// NOC emits LF-framed SSE with one JSON data line and optional heartbeats.
export async function* feedFrames(body, limit = wireLimit) {
  const decoder = new TextDecoder('utf-8', { fatal: true });
  const reader = body.getReader();
  let pending = '';
  try {
    for (;;) {
      const { value, done } = await reader.read();
      if (done) break;
      pending += decoder.decode(value, { stream: true });
      let end;
      while ((end = pending.indexOf('\n\n')) >= 0) {
        if (end > limit) throw new Error('Feed frame too large');
        const frame = pending.slice(0, end);
        pending = pending.slice(end + 2);
        const match = /^event: ([a-z]+)\ndata: ([^\n]+)$/.exec(frame);
        if (match) yield [match[1], JSON.parse(match[2])];
        else if (frame.startsWith('event:')) throw new Error('Invalid feed frame');
      }
      if (pending.length > limit) throw new Error('Feed frame too large');
    }
    if (pending + decoder.decode()) throw new Error('Feed ended with an incomplete frame');
  } finally {
    await reader.cancel().catch(() => {});
    reader.releaseLock();
  }
}

const safe = (value, bytes) => {
  // All projection strings cross a bounded C UTF-8 field. Truncate without
  // leaving an incomplete code point or a C NUL in a displayed string.
  if (typeof value !== 'string') return '';
  const raw = new TextEncoder().encode(value.slice(0, bytes).replaceAll('\0', '\uFFFD'));
  let end = Math.min(raw.length, bytes);
  while (end < raw.length && (raw[end] & 0xc0) === 0x80) --end;
  return new TextDecoder().decode(raw.subarray(0, end));
};

export function applyFloor(state, event, value) {
  const snapshot = event === 'snapshot';
  const next = cursorPattern.exec(value?.cursor);
  const source = snapshot ? value?.sessions : value?.upserts;
  if (!next || !Array.isArray(source) || (!snapshot && (event !== 'change' || !Array.isArray(value.removals)))) {
    throw new Error('Invalid FLOOR feed payload');
  }
  if (!snapshot) {
    const prev = cursorPattern.exec(state?.cursor);
    if (!prev || next[1] !== prev[1] || Number(next[2]) !== Number(prev[2]) + 1) throw new Error('FLOOR cursor gap');
  }
  const rows = new Map(snapshot ? [] : state.rows.map(row => [row.key, row]));
  for (const key of snapshot ? [] : value.removals) {
    if (typeof key !== 'string' || !sessionKey.test(key)) throw new Error('Invalid removed session');
    rows.delete(key);
  }
  for (const { session } of source) {
    if (typeof session?.key !== 'string' || !sessionKey.test(session.key) || typeof session.title !== 'string' ||
        !Number.isFinite(session.modified) || session.modified < 0 || session.modified >= Number.MAX_SAFE_INTEGER) throw new Error('Invalid FLOOR session');
    const { managed, job, digest, unread, cwd, promptPreview, answerPreview } = session;
    const row = { key: session.key, title: safe(session.title, 512), modified: Math.trunc(session.modified) };
    for (const [key, item] of Object.entries({ managed, job, digest, unread, cwd, promptPreview, answerPreview })) {
      if (item !== undefined) row[key] = item;
    }
    rows.set(session.key, row);
  }
  const requests = value.requests ?? (snapshot ? undefined : state?.requests);
  if (requests !== undefined && !Array.isArray(requests)) throw new Error('Invalid FLOOR requests');
  return { cursor: value.cursor, rows: [...rows.values()], ...(requests && { requests }) };
}

export function transcriptRows(value) {
  if (typeof value?.cursor !== 'string' || !value.cursor || value.cursor.length > 1024 || !Array.isArray(value.entries) ||
      (value.nextOffset != null && (!Number.isSafeInteger(value.nextOffset) || value.nextOffset <= 0))) {
    throw new Error('Invalid transcript page');
  }
  let line = 0, ordinal = 0;
  const rows = value.entries.map(entry => {
    const next = entry?.line;
    if (!Number.isSafeInteger(next) || next <= 0 || !Array.isArray(entry.body)) throw new Error('Invalid transcript entry');
    ordinal = next === line ? ordinal + 1 : 0;
    line = next;
    const text = entry.body.flatMap(piece => typeof piece?.text === 'string' ? [piece.text] : []).join('\n');
    return { id: `${line}:${String(ordinal).padStart(6, '0')}`, line, name: safe(entry.title, 512), text: safe(text, 3072) };
  });
  return { cursor: value.cursor, nextOffset: value.nextOffset ?? null, rows };
}

export function mergeTranscript(prior, page, mode) {
  if (!prior || mode === 'reset') return page;
  if (mode === 'older' && prior.cursor !== page.cursor) throw new Error('Transcript revision changed');
  const existing = new Set(prior.rows.map(row => row.id));
  const additions = page.rows.filter(row => !existing.has(row.id));
  return {
    cursor: page.cursor,
    nextOffset: mode === 'older' ? page.nextOffset : prior.nextOffset === null ? null : prior.nextOffset + additions.length,
    rows: mode === 'older' ? [...prior.rows, ...additions] : [...additions, ...prior.rows],
  };
}

export async function boundedJson(response) {
  if (!response.body) throw new Error('Empty JSON response');
  const reader = response.body.getReader();
  const decoder = new TextDecoder('utf-8', { fatal: true });
  let size = 0, text = '';
  try {
    for (;;) {
      const { done, value } = await reader.read();
      if (done) return JSON.parse(text + decoder.decode());
      size += value.length;
      if (size > wireLimit) throw new Error('Response too large');
      text += decoder.decode(value, { stream: true });
    }
  } finally {
    await reader.cancel().catch(() => {});
    reader.releaseLock();
  }
}
