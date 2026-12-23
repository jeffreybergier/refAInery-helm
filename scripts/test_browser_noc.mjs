// Runs the real WASM bundle in the user's dedicated pw test browser against
// synthetic data. No live credentials, provider writes, or deployed services.
import assert from 'node:assert/strict';
import { execFile, spawn } from 'node:child_process';
import { once } from 'node:events';
import { homedir } from 'node:os';
import { join } from 'node:path';
import { createInterface } from 'node:readline';
import { setTimeout as delay } from 'node:timers/promises';
import { promisify } from 'node:util';

const [noc, bundle] = process.argv.slice(2);
if (!noc || !bundle) throw new Error('Usage: node scripts/test_browser_noc.mjs NOC_CHECKOUT BUILT_WASM_BUNDLE');
const fixture = spawn(process.execPath, [new URL('../source/tests/browser_noc_fixture.mjs', import.meta.url).pathname, noc, bundle],
  { stdio: ['ignore', 'pipe', 'inherit'] });
const finished = once(fixture, 'exit');
const pw = async (...args) => JSON.parse((await promisify(execFile)(join(homedir(), '.local/bin/pw'), args,
  { timeout: 15_000 })).stdout);
let tab;
try {
  const lines = createInterface({ input: fixture.stdout });
  const first = await lines[Symbol.asyncIterator]().next();
  assert(!first.done, 'fixture did not start');
  const { origin, bootstrap } = JSON.parse(first.value);
  assert.equal((await fetch(`${origin}/helm/context`)).status, 401);
  tab = String((await pw('open', bootstrap)).tabId);
  const observe = () => pw('evaljs', tab, `(() => ({ title: document.title, isolated: crossOriginIsolated,
    state: document.querySelector('#status')?.textContent,
    visible: !document.querySelector('canvas')?.hidden,
    position: JSON.parse(Object.entries(sessionStorage).find(([key]) => key.startsWith('refainery-helm-position:'))?.[1] ?? 'null')?.pos
  }))()`);
  async function until(predicate) {
    for (let i = 0; i < 45; i++) {
      const state = await observe();
      if (predicate(state)) return state;
      await delay(200);
    }
    assert.fail(`Unexpected browser state: ${JSON.stringify(await observe())}`);
  }
  await until(x => x.isolated && x.state === 'FLOOR: current');
  await pw('click', tab, '--selector', 'canvas');
  await pw('press', tab, '2');
  await pw('press', tab, 'Enter');
  const end = await until(x => x.title === 'Fixture FLOOR r1' && x.position > 0);
  await pw('press', tab, 'PageUp');
  const reading = await until(x => x.position > 0 && x.position < end.position);
  await pw('goto', tab, `${origin}/helm/`);
  await until(x => x.title === 'Fixture FLOOR r1' && x.state === 'FLOOR: current' && x.position === reading.position);
  await pw('click', tab, '--selector', 'canvas');
  await pw('press', tab, 'l');
  const older = await until(x => x.position > reading.position);
  fixture.kill('SIGHUP');
  await until(x => x.title === 'Fixture FLOOR r2' && x.position === older.position);
  fixture.kill('SIGUSR1');
  await until(x => x.visible && x.state === 'FLOOR: cached or reconnecting');
  fixture.kill('SIGUSR1');
  await until(x => x.title === 'Fixture FLOOR r2' && x.state === 'FLOOR: current' && x.position === older.position);
  fixture.kill('SIGUSR2');
  await until(x => !x.visible && /no longer authorized/.test(x.state));
  console.log('WASM/NOC smoke: protected context, live session, keyboard paging, reload position, live update, reconnect and revocation passed.');
} finally {
  if (tab) await pw('close', tab).catch(() => {});
  fixture.kill('SIGTERM');
  await finished;
}
