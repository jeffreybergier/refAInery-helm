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

const [noc, bundle, variant] = process.argv.slice(2);
if (!noc || !bundle) throw new Error('Usage: node scripts/test_browser_noc.mjs NOC_CHECKOUT BUILT_WASM_BUNDLE');
const fixture = spawn(process.execPath, [new URL('./browser_noc_fixture.mjs', import.meta.url).pathname, noc, bundle],
  { stdio: ['ignore', 'pipe', 'inherit'], env: { ...process.env, HELM_BROWSER_FIXTURE_WRITES: variant === '--workspace' ? '1' : '0' } });
const finished = once(fixture, 'exit');
const pw = async (...args) => JSON.parse((await promisify(execFile)(join(homedir(), '.local/bin/pw'), args,
  { timeout: 15_000 })).stdout);
let tab;
try {
  const lines = createInterface({ input: fixture.stdout });
  const first = await lines[Symbol.asyncIterator]().next();
  assert(!first.done, 'fixture did not start');
  const { origin, bootstrap } = JSON.parse(first.value);
  assert.equal((await fetch(`${origin}/foundry/context`)).status, 401);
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
  if (variant === '--workspace') await verifyWorkspace(); /* isolated mutations only */
  else {
  await pw('click', tab, '--selector', 'canvas');
  await pw('press', tab, '2');
  await pw('press', tab, 'Enter');
  const end = await until(x => x.title === 'Fixture FLOOR r1' && x.position > 0);
  await pw('press', tab, 'PageUp');
  const reading = await until(x => x.position > 0 && x.position < end.position);
  await pw('goto', tab, `${origin}/foundry/`);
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
  }
  async function verifyWorkspace() {
    const click = selector => pw('click', tab, '--selector', selector);
    async function named(label, tag = 'button', prefix = false) {
      const { selector } = await pw('evaljs', tab, `(() => {
        const root = document.querySelector('#workspace');
        const text = ${JSON.stringify(label)};
        let node = [...root.querySelectorAll(${JSON.stringify(tag)})].find(node =>
          node.checkVisibility() && (${prefix} ? node.textContent.startsWith(text) : node.textContent === text));
        if (!node) return {};
        const route = [];
        while (node !== root) {
          route.unshift(':nth-child(' + ([...node.parentElement.children].indexOf(node) + 1) + ')');
          node = node.parentElement;
        }
        return { selector: '#workspace > ' + route.join(' > ') };
      })()`);
      assert(selector, `No visible ${tag}: ${label}`);
      await click(selector);
    }
    const wait = text => pw('wait', tab, '--text', text, '--timeout', '12000');
    const fill = (selector, text) => pw('fill', tab, '--selector', selector, '--text', text);
    await click('#workspace-toggle');
    await wait('Queued with no transcript');
    await wait('Fixture FLOOR r1');
    await named('1 spawned session', 'summary');
    await wait('Spawned transcript');
    const opText = '  Workbench 🐻\n日本語  ';
    const goalSelector = '#workspace .workspace-dock textarea';
    await fill(goalSelector, opText);
    await pw('wait', tab, '--selector', '#workspace .workspace-dock button[type=submit]:enabled', '--timeout', '12000');
    const composing = await pw('evaljs', tab, `(() => {
      const input = document.querySelector(${JSON.stringify(goalSelector)});
      input.dispatchEvent(new CompositionEvent('compositionstart', { bubbles: true }));
      input.form.requestSubmit();
      const sent = input.disabled;
      input.dispatchEvent(new CompositionEvent('compositionend', { bubbles: true, data: '日本語' }));
      input.focus();
      return { sent, labeled: [...input.labels].some(label => label.textContent.trim() === 'Submit goal') };
    })()`);
    assert.deepEqual(composing, { sent: false, labeled: true });
    await pw('press', tab, 'Tab');
    const focused = await pw('evaljs', tab, `({ label: document.activeElement.textContent, tag: document.activeElement.tagName,
      html: document.activeElement.outerHTML.slice(0, 200) })`);
    assert.equal(focused.label, 'Submit goal', JSON.stringify(focused));
    await pw('press', tab, 'Enter');
    await wait('Outcome unknown. See Saved operations before trying again.');
    await pw('goto', tab, `${origin}/foundry/`);
    await until(x => x.isolated && x.state === 'FLOOR: current');
    await click('#workspace-toggle');
    await wait('Saved operations (1)');
    await named('Resolve or retry exact operation');
    await wait('Accepted by FLOOR.');
    await named('Messages');
    await wait('Fixture chat');
    await named('Fixture chat');
    await wait('Fixture conversation');
    await fill('#workspace .workspace-dock textarea', 'Fixture chat 🐰');
    await named('Send message');
    await wait('Accepted by Matrix; delivery not confirmed.');
    await named('Mail');
    await wait('Fixture mail ·');
    await named('Fixture mail ·', 'button', true);
    await wait('Inert fixture HTML');
    const inert = await pw('evaljs', tab, `({ executed: !!document.body.dataset.mailExecuted,
      requested: performance.getEntriesByType('resource').some(entry => entry.name.endsWith('/remote-fixture-probe')) })`);
    assert.deepEqual(inert, { executed: false, requested: false });
    await named('Compose email');
    await fill('#workspace input[name=mail-to]', 'test@example.test');
    await fill('#workspace input[name=mail-subject]', 'Fixture reviewed send');
    await fill('#workspace textarea[name=mail-body]', 'Fixture mail body');
    await named('Review email');
    await wait('Review exactly what will be queued');
    await named('Confirm and queue email');
    await wait('Queued by MESS; delivery not confirmed.');
    await named('Config');
    await wait('Fixture operation counts');
    await named('Fixture operation counts', 'summary');
    const counts = await pw('evaljs', tab, `JSON.parse([...document.querySelectorAll('#helm-skills pre')][0].textContent)`);
    assert.deepEqual({ goals: counts.goals, attempts: counts.attempts, exact: counts.exact,
      chats: counts.chats, email: counts.email }, { goals: 1, attempts: 2, exact: [opText], chats: 1, email: 1 });
    fixture.kill('SIGUSR2');
    await until(x => !x.visible && /no longer authorized/.test(x.state));
    console.log('HELM workspace smoke: queued run and child disclosure, exact durable goal retry after reload, chat, inert mail, reviewed queue, Config and revocation passed.');
  }
} finally {
  if (tab) await pw('close', tab).catch(() => {});
  fixture.kill('SIGTERM');
  await finished;
}
