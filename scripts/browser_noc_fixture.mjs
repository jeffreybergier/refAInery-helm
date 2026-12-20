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
const hub = {
  floorConnected: () => available,
  call: async (method, input) => {
    if (!available) return { status: 503 };
    if (method === 'floor.sessionSnapshot') return { result: { requests: [], rows: [{
      revision: String(revision), session: { key, title: `Fixture FLOOR r${revision}`, modified: 41.5 + revision },
    }] } };
    if (method === 'floor.sessionOperation' && input.op === 'detail' && input.key === key) {
      const query = new URLSearchParams(input.query);
      const offset = Number(query.get('offset') ?? 0);
      const total = 179 + revision;
      const entries = Array.from({ length: total }, (_, i) => ({ line: total - i, title: 'Fixture operator',
        body: [{ format: 'plain', text: `Fixture transcript line ${total - i}  工房` }] }));
      const after = /^fixture-(\d+)$/.exec(query.get('after'));
      const cursor = `fixture-${revision}`;
      if (after && +after[1] <= revision) {
        return { result: { entries: entries.slice(0, revision - Number(after[1])), cursor, nextOffset: null, reset: false } };
      }
      return { result: { entries: entries.slice(offset, offset + 40), cursor,
        ...(query.has('after') ? { reset: true } : {}), nextOffset: offset + 40 < entries.length ? offset + 40 : null } };
    }
    return { status: 404 };
  },
};
const web = await listenForWeb({ host: '127.0.0.1', port: 0, hub, pats, foundryDirectory: resolve(bundlePath) });
const origin = `http://127.0.0.1:${web.port}`;
const route = `/start-${randomBytes(16).toString('hex')}`;
const bootstrap = createServer(async (req, res) => {
  if (req.method !== 'GET' || req.url !== route) { res.writeHead(404).end(); return; }
  bootstrap.close();
  try {
    const response = await fetch(`${origin}/foundry/`, { method: 'POST', redirect: 'manual',
      headers: { Origin: origin, 'Content-Type': 'application/x-www-form-urlencoded' }, body: new URLSearchParams({ pat }) });
    const cookie = response.headers.get('set-cookie');
    if (response.status !== 303 || !cookie) throw new Error('Fixture login failed');
    res.writeHead(303, { Location: `${origin}/foundry/`, 'Set-Cookie': cookie, 'Cache-Control': 'no-store' }).end();
  } catch { res.writeHead(500).end(); }
});
bootstrap.listen(0, '127.0.0.1');
await once(bootstrap, 'listening');
console.log(JSON.stringify({ origin, bootstrap: `http://127.0.0.1:${bootstrap.address().port}${route}`, pid: process.pid }));
process.on('SIGHUP', () => { ++revision; });
process.on('SIGUSR1', () => { available = !available; });
process.on('SIGUSR2', () => { valid = false; void pats.refresh(); });
process.on('SIGTERM', async () => { bootstrap.close(); await web.close(); pats.close(); });
