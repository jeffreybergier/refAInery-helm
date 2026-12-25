import { sessionKey } from './workspace-protocol.mjs';

const requestKey = /^request-[\w-]+$/;
const agentKey = /^agent-\d{3,6}$/;
const active = new Set(['queued', 'starting', 'running', 'waiting', 'cancelling', 'blocked', 'interrupted']);
export const cancellable = request => active.has(request?.status) && !request.cancelRequested && request.status !== 'cancelling';

export function timeline({ sessions = [], requests = [] }, { scope = 'managed', search = '', unread = false, sort = scope === 'managed' ? 'submitted' : 'updated' } = {}) {
  const items = new Map();
  const group = key => {
    if (!items.has(key)) items.set(key, { key, children: [] });
    return items.get(key);
  };
  const requestsByRun = new Map();
  for (const request of requests) {
    const id = request.id ?? request.requestId;
    if (requestKey.test(id ?? '')) {
      group(id).request = request;
      if (request.runId) requestsByRun.set(request.runId, id);
    }
  }
  for (const session of sessions) {
    const managed = session?.managed;
    if (managed?.runId && managed.requestId) requestsByRun.set(managed.runId, managed.requestId);
  }
  for (const session of sessions) {
    if (!session?.key) continue;
    const managed = session.managed;
    const unit = group(managed?.requestId || requestsByRun.get(managed?.runId) || managed?.runId || session.key);
    if (managed && !(managed.isRoot ?? managed.agentId === 'agent-001')) unit.children.push(session);
    else if (!unit.session || unit.session.modified < session.modified) unit.session = session;
  }
  const query = search.trim().toLocaleLowerCase();
  const match = row => row && (!unread || row.unread) && [row.title, row.cwd, row.promptPreview, row.answerPreview, row.goal, row.managed?.kind]
    .some(value => typeof value === 'string' && value.toLocaleLowerCase().includes(query));
  const rows = [...items.values()].flatMap(unit => {
    const managed = unit.request || unit.session?.managed || unit.children.length;
    if ((scope === 'pi' && managed) || (scope === 'managed' && !managed)) return [];
    const children = unit.children.filter(match).sort((a, b) => a.key.localeCompare(b.key));
    if (!children.length && !match(unit.session) && (!unit.request || (!match(unit.request) && (query || unread)))) return [];
    return [{ ...unit, children }];
  });
  const updated = unit => Math.max(unit.session?.modified ?? 0, ...unit.children.map(x => x.modified || 0));
  const submitted = unit => Date.parse(unit.request?.receivedAt ?? unit.session?.job?.receivedAt ?? '') ||
    Date.parse(unit.session?.digest?.firstActivity ?? '') || updated(unit);
  const diff = (a, b) => sort === 'submitted' ? submitted(b) - submitted(a) : sort === 'updated-asc' ? updated(a) - updated(b) : updated(b) - updated(a);
  return rows.sort((a, b) => diff(a, b) || a.key.localeCompare(b.key));
}

export function reachable({ agents = [] }, root) {
  const byId = new Map(agents.map(agent => [agent.id, agent])), seen = new Set(), pending = [root];
  while (pending.length) {
    const id = pending.pop();
    if (seen.has(id)) continue;
    seen.add(id);
    for (const child of byId.get(id)?.allowedAgents ?? []) if (!seen.has(child)) pending.push(child);
  }
  return agents.filter(x => seen.has(x.id));
}

function valid(value, pattern) {
  if (typeof value !== 'string' || !pattern.test(value)) throw new Error('Invalid target');
  return value;
}
function message(value) {
  if (typeof value !== 'string' || !value.trim() || value.length > 65536) throw new Error('Enter a nonblank message');
  return value;
}

export function command(type, data, operationId) {
  if (type === 'goal') return { slot: 'goal', path: '/api/requests', intent: 'submit', retry: true,
    body: { operationId, goal: message(data.text), root: data.root, priority: data.priority, timeBound: data.timeBound, thinkingLevels: data.thinkingLevels } };
  if (type === 'reply' || type === 'followup') {
    const key = valid(data.key, sessionKey), reply = type === 'reply';
    return { slot: `${type}:${key}`, path: `/api/pi-sessions/${key}/${reply ? 'reply' : 'prompt'}`, intent: reply ? 'reply' : 'submit',
      body: reply ? { operationId, message: message(data.text) } : { prompt: message(data.text) }, retry: reply };
  }
  if (type === 'cancel' || type === 'wrap-up' || type === 'steer') {
    const request = valid(data.id, requestKey), steer = type === 'steer';
    const suffix = steer ? `agents/${valid(data.agent, agentKey)}/steer` : type;
    return { slot: `${request}:${suffix}`, path: `/api/requests/${request}/${suffix}`, intent: type, retry: true,
      body: { operationId, ...(steer ? { message: message(data.text) } : {}) } };
  }
  if (type === 'chat') {
    const id = valid(data.id, /^![^\s/]{1,500}$/u);
    return { slot: `chat:${id}`, path: '/api/mess/send', intent: 'mess-send', retry: true,
      body: { id, operationId, text: message(data.text), provider: data.provider, account: data.account },
      probe: `/api/mess/send-status?operationId=${encodeURIComponent(operationId)}` };
  }
  if (type === 'mailQueue') return { slot: `mail:${data.account}`, path: '/api/mess/mail', intent: 'mess-mail', retry: false,
    body: { action: 'queue', token: data.token } };
  throw new Error('Unsupported operation');
}

export function deliveryStatus(op, { status, body }) {
  if (status >= 200 && status < 300) {
    if (op.intent === 'mess-send') {
      if (body?.status === 'matrix-accepted') return { state: 'accepted', body };
      if (body?.status === 'failed') return { state: 'rejected', body };
      return { state: 'unknown', body };
    }
    if (op.intent === 'mess-mail' && body?.status !== 'queued') return { state: 'unknown', body };
    if (!body || typeof body !== 'object' || Array.isArray(body) || body.error) return { state: 'unknown' };
    if (op.slot === 'goal' && (body.status !== 'queued' || !requestKey.test(body.requestId ?? ''))) return { state: 'unknown' };
    if (op.intent === 'reply' && body.replyAccepted !== true) return { state: 'unknown' };
    if (op.slot.startsWith('followup:') && body.accepted !== true) return { state: 'unknown' };
    return { state: 'accepted', body };
  }
  return { state: status >= 400 && status < 500 && status !== 408 && status !== 401 ? 'rejected' : 'unknown', body };
}

export async function sendOperation(op, request, { retrying = false } = {}) {
  if (retrying && !op.retry) return { state: 'unknown' };
  try {
    if (retrying && op.probe) {
      const lookup = await request(op.probe, { method: 'GET' });
      if (lookup.status !== 404) return deliveryStatus(op, lookup);
    }
    return deliveryStatus(op, await request(op.path, { method: 'POST',
      headers: { 'Content-Type': 'application/json', 'X-RefAInery-Request': op.intent }, body: JSON.stringify(op.body) }));
  } catch { return { state: 'unknown' }; }
}
