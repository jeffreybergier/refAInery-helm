// Isolated browser smoke fixture. The bootstrap listener signs in once with a
// generated PAT against this synthetic NOC; no production files or credentials.
import { randomBytes } from 'node:crypto';
import { createServer } from 'node:http';
import { once } from 'node:events';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const [nocPath, bundlePath] = process.argv.slice(2);
if (!nocPath || !bundlePath) throw new Error('Usage: node scripts/browser_noc_fixture.mjs NOC_CHECKOUT BUILT_WASM_BUNDLE');
const load = name => import(pathToFileURL(resolve(nocPath, 'source', name)));
const { createPatStore } = await load('pats.js');
const { listenForWeb } = await load('web.js');
const pat = `rfn_${randomBytes(32).toString('hex')}`;
let valid = true, available = true, revision = 1;
const pats = createPatStore(() => valid ? [pat] : []);
await pats.refresh();
const key = '1'.repeat(64);
const writes = process.env.HELM_BROWSER_FIXTURE_WRITES === '1';
const child = '2'.repeat(64), room = '!workspace:fixture.test';
const effects = new Map(), attempts = new Map(), chat = new Map();
const reviews = new Set();
const fixtureMail = { id: 'message-1', subject: 'Fixture mail', from: [{ addr: 'fixture@example.test' }],
  to: [{ addr: 'mailbox@example.test' }], cc: [], text: '', htmlOnly: true, hasHtml: true, seen: true, attachments: [] };
const rootSession = () => ({ key, title: `Fixture FLOOR r${revision}`, modified: 41.5 + revision,
  ...(writes && { unread: true, managed: { requestId: 'request-fixture', runId: 'run-fixture', agentId: 'agent-001',
    kind: 'Fixture operator', isRoot: true, status: 'complete' }, job: { receivedAt: '2026-01-01', status: 'succeeded' } }) });
const hub = {
  floorConnected: () => available,
  call: async (method, input) => {
    if (!available) return { status: 503 };
    if (method === 'floor.sessionSnapshot') return { result: {
      requests: writes ? [{ id: 'request-queued', title: 'Queued with no transcript', status: 'queued', receivedAt: '2026-01-02' }] : [],
      rows: [{ revision: String(revision), session: rootSession() }, ...(writes ? [{ revision: '1', session: {
        key: child, title: 'Spawned transcript', modified: 41, managed: { runId: 'run-fixture', agentId: 'agent-002', status: 'complete' },
      } }] : [])],
    } };
    if (method === 'floor.roots') return { result: { roots: ['orchestrator'], defaultRoot: 'orchestrator', agents: [
      { id: 'orchestrator', allowedAgents: ['child'], thinkingLevels: ['low', 'medium'], defaultThinkingLevel: 'medium' },
      { id: 'child', thinkingLevels: ['high'] },
    ] } };
    if (method === 'floor.requests') return { result: [{ id: 'request-queued', title: 'Queued with no transcript', status: 'queued', canWrapUp: false }] };
    if (method === 'floor.sessionOperation' && input.op === 'config') return { result: {
      agents: [{ name: 'Fixture agent' }], tools: [{ name: 'Fixture tool', parameters: ['off'] }],
      skills: [{ name: 'Fixture operation counts', goals: effects.size, attempts: [...attempts.values()].reduce((a, b) => a + b, 0),
        exact: [...effects.values()].map(row => row.goal), chats: chat.size, email: reviews.size }],
      pi: { catalog: { probedAt: Date.now() } },
    } };
    if (method === 'floor.sessionOperation' && input.op === 'statistics') return { result: { tokens: 42 } };
    if (method === 'floor.sessionOperation' && input.op === 'read' && writes) return { result: { marked: 1 } };
    if (method === 'floor.submit' && writes) {
      attempts.set(input.operationId, (attempts.get(input.operationId) ?? 0) + 1);
      if (!effects.has(input.operationId)) { effects.set(input.operationId, input); return { status: 504 }; }
      if (JSON.stringify(effects.get(input.operationId)) !== JSON.stringify(input)) return { status: 409 };
      return { result: { requestId: 'request-fixture', runId: null, status: 'queued' } };
    }
    if (method === 'floor.sessionOperation' && input.op === 'detail' && input.key === key) {
      const query = new URLSearchParams(input.query);
      const offset = Number(query.get('offset') ?? 0);
      const total = 179 + revision;
      const entries = Array.from({ length: total }, (_, i) => ({ line: total - i, title: 'Fixture operator',
        body: [{ format: 'plain', text: `Fixture transcript line ${total - i}  工房` }] }));
      const after = /^fixture-(\d+)$/.exec(query.get('after'));
      const cursor = `fixture-${revision}`;
      const detail = { summary: rootSession(), canReply: writes, tips: [{ line: 12, timestamp: '2026-01-01' }], statisticsRevision: cursor };
      if (after && +after[1] <= revision) {
        return { result: { ...detail, entries: entries.slice(0, revision - Number(after[1])), cursor, nextOffset: null, reset: false } };
      }
      return { result: { ...detail, entries: entries.slice(offset, offset + 40), cursor,
        ...(query.has('after') ? { reset: true } : {}), nextOffset: offset + 40 < entries.length ? offset + 40 : null } };
    }
    return { status: 404 };
  },
  onMessChange: () => () => {},
  async callModule(role, method, input) {
    if (role !== 'mess') return { status: 404 };
    if (method === 'mess.conversations') return { result: { conversations: [{ id: room, title: 'Fixture chat',
      provider: 'matrix', account: 'fixture', sendText: true }], next: null } };
    if (method === 'mess.history' && input.id === room) return { result: { messages: [
      { id: '$welcome', sender: 'Fixture correspondent', timestamp: 1710000000000, text: 'Fixture conversation' },
      ...[...chat.values()].map((text, i) => ({ id: `$message-${i}`, sender: 'Fixture operator', timestamp: 1710000001000 + i, text })),
    ], next: null } };
    if (method === 'mess.send' && writes && input.id === room) {
      chat.set(input.operationId, input.text); return { result: { status: 'matrix-accepted', eventId: '$sent' } };
    }
    if (method === 'mess.mail') {
      switch (input.action) {
        case 'accounts': return { result: { accounts: [{ name: 'Fixture mail account', local: true, default: true }] } };
        case 'mailboxes': return { result: { mailboxes: [{ id: 'fixture-inbox', role: 'inbox', name: 'Inbox' }] } };
        case 'list': case 'search': return { result: { messages: [fixtureMail], nextPage: null } };
        case 'read': return { result: fixtureMail };
        case 'thread': return { result: { messages: [{ ...fixtureMail, mailbox: 'fixture-inbox' }] } };
        case 'content': return { result: { html: '<h3>Inert fixture HTML</h3><script>document.body.dataset.mailExecuted=1</script><img src="/remote-fixture-probe" alt="Blocked image">' } };
        case 'draft': if (writes) return { result: { from: 'sender@example.test', to: '', subject: '', body: '' } }; break;
        case 'review': if (writes) return { result: { token: 'fixture-review', preview: { from: 'sender@example.test', ...input.input } } }; break;
        case 'queue': if (writes && input.input.token === 'fixture-review' && !reviews.has(input.input.token)) {
          reviews.add(input.input.token); return { result: { status: 'queued' } };
        } break;
      }
    }
    return { status: 404 };
  },
};
const web = await listenForWeb({ host: '127.0.0.1', port: 0, hub, pats, helmDirectory: resolve(bundlePath), helmWrites: writes });
const origin = `http://127.0.0.1:${web.port}`;
const route = `/start-${randomBytes(16).toString('hex')}`;
const bootstrap = createServer(async (req, res) => {
  if (req.method !== 'GET' || req.url !== route) { res.writeHead(404).end(); return; }
  bootstrap.close();
  try {
    const response = await fetch(`${origin}/helm/`, { method: 'POST', redirect: 'manual',
      headers: { Origin: origin, 'Content-Type': 'application/x-www-form-urlencoded' }, body: new URLSearchParams({ pat }) });
    const cookie = response.headers.get('set-cookie');
    if (response.status !== 303 || !cookie) throw new Error('Fixture login failed');
    res.writeHead(303, { Location: `${origin}/helm/workspace.html`, 'Set-Cookie': cookie, 'Cache-Control': 'no-store' }).end();
  } catch { res.writeHead(500).end(); }
});
bootstrap.listen(0, '127.0.0.1');
await once(bootstrap, 'listening');
console.log(JSON.stringify({ origin, bootstrap: `http://127.0.0.1:${bootstrap.address().port}${route}`, pid: process.pid }));
process.on('SIGHUP', () => { ++revision; });
process.on('SIGUSR1', () => { available = !available; });
process.on('SIGUSR2', () => { valid = false; void pats.refresh(); });
process.on('SIGTERM', async () => { bootstrap.close(); await web.close(); pats.close(); });
