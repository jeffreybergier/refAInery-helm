// @relation(RF-SWT-BUNK-E2E, scope=range_start, role=Test)
// Run make test-bunk-e2e in HELM with sibling refAInery-noc, Node with
// node:sqlite, openssl, cardamum, calendula, Python 3 + libblake3.so and the
// io-pimdir 0.19.1 Cargo migration (or set BUNK_TEST_SCHEMA to 0001_init.sql).
// No daemon, existing profile, PIM config, upstream sync or provider double.
import assert from 'node:assert/strict';
import test from 'node:test';
import { execFile, execFileSync } from 'node:child_process';
import { randomBytes } from 'node:crypto';
import { once } from 'node:events';
import { mkdtempSync, readFileSync, rmSync, watch } from 'node:fs';
import { createServer, connect } from 'node:net';
import { join } from 'node:path';
import { getCACertificates, setDefaultCACertificates } from 'node:tls';
import { DatabaseSync } from 'node:sqlite';
import { fileURLToPath } from 'node:url';
import { card, series, event, fixture, fingerprint, schema } from '../../refAInery-noc/tests/bunk-provider-fixture.mjs';

const probe = fileURLToPath(new URL('../build/bunk-e2e', import.meta.url));
const leap = '2028-02-29', ny = 'America/New_York';
const excluded = /PHOTO|U0VDUkVU|SECRET|PRIVATE|private-id|private-series|VCARD|VCALENDAR|VEVENT|VALARM|VTODO|RRULE:|rfn_[a-f0-9]{64}/i;
const oldSeries = series.replaceAll('20240310', '20280312').replaceAll('20240311', '20280313')
  .replaceAll('20240312', '20280314');

function seed({ add }) {
  for (let i = 1; i <= 110; ++i) add('b', i, card, 'contact');
  add('other', 1, card, 'contact');
  add('other', 2, card.replace('星 Test', 'Remove'), 'contact');
  add('c', 1, event(oldSeries));
  add('hidden', 1, event('UID:private-series\nSUMMARY:Span\nDTSTART;VALUE=DATE:20270227\nDTEND;VALUE=DATE:20270302'));
  add('tasks', 1, 'BEGIN:VCALENDAR\nVERSION:2.0\nBEGIN:VTODO\nSUMMARY:PRIVATE\nEND:VTODO\nEND:VCALENDAR', 'task');
  for (const [id, title, start, end] of [
    [2, 'Before', '20270228T040000', '20270228T050000'],
    [3, 'Midnight', '20280313T030000', '20280313T040000'],
    [4, 'Last', '20300301T045959', '20300301T060000'],
    [5, 'After', '20300301T050000', '20300301T060000'],
  ]) add('c', id, event(`UID:${id}\nSUMMARY:${title}\nDTSTART:${start}Z\nDTEND:${end}Z`));
}

function change({ add, db }) {
  db.exec(`UPDATE items SET deleted=1 WHERE collection='other' AND seq=2;
    DELETE FROM items WHERE collection='hidden' OR (collection IN ('b','c') AND seq=1);
    DELETE FROM collections WHERE id='hidden'`);
  add('b', 1, card.replace('星 Test', 'Edited'), 'contact');
  add('c', 1, event(oldSeries.replace('T130000', 'T123000')));
  // Enough new rows to force pagination even on a true incremental refresh.
  for (let i = 111; i <= 220; ++i) add('b', i, card.replace('星 Test', 'Added'), 'contact');
}

// Include the root directory itself and watch for short-lived writer locks
// (owner.lock, objects.lock) that might disappear before the final comparison.
function guard(t, store) {
  const before = fingerprint(store);
  const writes = [];
  const watcher = watch(store, (action, file) => writes.push([action, file]));
  t.after(() => watcher.close());
  return () => {
    watcher.close();
    assert.deepEqual(writes, [], 'unexpected PIM write or lock');
    assert.deepEqual(fingerprint(store), before);
  };
}

function replica(path) {
  const db = new DatabaseSync(path, { readOnly: true });
  try {
    const rows = table => db.prepare(`SELECT * FROM bunk_${table} ORDER BY 1,2`).all();
    const data = Object.fromEntries(['books','contacts','calendars','occurrences','fields'].map(k => [k, rows(k)]));
    assert.ok(!excluded.test(JSON.stringify(data)), 'excluded provider material in replica');
    return { meta: rows('meta')[0], version: rows('version')[0], data };
  } finally { db.close(); }
}

// Check the serialized provider pages too: testing only persisted fields
// would miss leaks that a client discarded before publishing.
async function readPages(session, cursor) {
  const rows = [];
  for (let i = 0; i < 100; ++i) {
    const response = await session(cursor);
    assert.equal(response.status, 200);
    const body = await response.text();
    assert.ok(!excluded.test(body), 'excluded provider material on wire');
    const page = JSON.parse(body);
    assert.equal(page.reset, !cursor);
    rows.push(...page.rows);
    if (!page.more) return rows;
    cursor = page.cursor;
  }
  assert.fail('session pagination did not terminate');
}

function verifyInitial({ meta, data }) {
  assert.deepEqual([meta.ready, meta.first_day, meta.last_day, meta.zone], [1, '2027-02-28', '2030-02-28', ny]);
  const { contacts, books, calendars, occurrences, fields } = data;
  assert.deepEqual([books.length, contacts.length, calendars.length], [2, 112, 2]);
  const twins = contacts.filter(c => c.name === '星 Test');
  assert.equal(new Set(twins.map(c => c.id)).size, 111);
  assert.equal(new Set(twins.map(c => c.parent)).size, 2);
  const values = row => fields.filter(f => f.id === row.id).map(f => f.value);
  for (const value of ['123','456','--02-29','First\nSecond, long text']) assert.ok(values(twins.at(-1)).includes(value));
  const find = title => occurrences.find(o => o.title === title);
  const span = find('Span'), moved = find('Moved');
  assert.notEqual(span.parent, moved.parent);
  assert.deepEqual([span.all_day, span.first_day, span.last_day], [1, '2027-02-27', '2027-03-01']);
  assert.deepEqual([find('Midnight').last_day, find('Midnight').end_time], ['2028-03-12', '00:00']);
  assert.equal(find('Last').first_day, '2030-02-28');
  assert.ok(!find('Before') && !find('After'));
  assert.deepEqual([moved.recurring, moved.start, moved.start_time, moved.location], [1, '2028-03-12T17:00:00Z', '13:00', 'Room']);
  for (const value of ['新しい\nLine','https://moved.invalid','Guest','Host','15 minutes before start'])
    assert.ok(values(moved).join('|').includes(value));
  const daily = occurrences.filter(o => o.title === 'Daily');
  assert.equal(occurrences.length, 1097 - 2 + 3);
  assert.equal(new Set(daily.map(o => o.first_day)).size, 1097 - 3);
  for (const day of ['12','13','14']) assert.ok(!daily.some(o => o.first_day === `2028-03-${day}`));
  for (const [day, utc] of [['11','15'],['15','14']]) {
    const row = daily.find(o => o.first_day === `2028-03-${day}`);
    assert.deepEqual([row.start_time, row.start], ['10:00', `2028-03-${day}T${utc}:00:00Z`]);
  }
}

// A byte-transparent gate interrupts TLS without changing origin/profile or
// replacing HELM's transport. Only NOC terminates TLS and authorizes requests.
async function start(t, store, pats) {
  const { listenForWebListeners } = await import('../../refAInery-noc/source/web.js');
  const ca = join(process.env.HOME, 'cert.pem'), key = join(process.env.HOME, 'key.pem');
  execFileSync('openssl', ['req','-x509','-newkey','rsa:2048','-nodes','-days','1','-subj','/CN=127.0.0.1',
    '-addext','subjectAltName=IP:127.0.0.1','-keyout',key,'-out',ca], { stdio: 'ignore' });
  let noc, online = true;
  const gate = createServer(client => {
    if (!online || !noc) return client.destroy();
    const upstream = connect(noc.web.port, '127.0.0.1');
    for (const [a,b] of [[client,upstream],[upstream,client]]) {
      a.on('error', () => b.destroy()).on('close', () => b.destroy());
      a.pipe(b);
    }
  });
  gate.listen(0, '127.0.0.1');
  await once(gate, 'listening');
  t.after(() => gate.close());
  const origin = `https://127.0.0.1:${gate.address().port}`;
  noc = await listenForWebListeners({ hub: {}, pats, port: 0, localPort: 0, publicOrigin: origin,
    tls: { cert: readFileSync(ca), key: readFileSync(key) }, bunk: { store } });
  t.after(noc.close);
  const roots = getCACertificates('default');
  setDefaultCACertificates([readFileSync(ca, 'utf8')]);
  t.after(() => setDefaultCACertificates(roots));
  const route = '/api/bunk/sync?from=2027-02-28&until=2030-03-01&zone=America%2FNew_York';
  const local = `http://127.0.0.1:${noc.local.port}${route}`;
  return { origin, ca, url: origin + route, local, setOnline(value) { online = value; } };
}

test('real BUNK provider → PAT-protected NOC → native HELM SQLite', async t => {
  assert.ok(schema, 'install io-pimdir 0.19.1 migration or set BUNK_TEST_SCHEMA');
  const home = mkdtempSync('/tmp/helm-bunk-');
  t.after(() => rmSync(home, { recursive: true, force: true }));
  const { PATH } = process.env;
  process.env = { PATH, HOME: home, TMPDIR: home, XDG_CONFIG_HOME: home, XDG_STATE_HOME: home,
    XDG_DATA_HOME: home, XDG_CACHE_HOME: home, LANG: 'C.UTF-8' };
  const { createPatStore } = await import('../../refAInery-noc/source/pats.js');
  const source = fixture(t);
  seed(source);
  const pat = 'rfn_' + randomBytes(32).toString('hex');
  let allowed = [pat];
  const pats = createPatStore(() => allowed);
  t.after(pats.close);
  await pats.refresh();
  const server = await start(t, source.store, pats);
  const path = join(home, 'replica.db');

  async function sync(expected, { today = leap, zone = ny, file = path, stop = false } = {}) {
    const args = [server.origin, server.ca, file, today, stop ? 'stop' : 'complete'];
    const output = await new Promise((resolve, reject) => {
      const child = execFile(probe, args, { cwd: home, env: { ...process.env, TZ: zone }, timeout: 90000 },
        (error, stdout) => error ? reject(error) : resolve(stdout));
      child.stdin.end(pat + '\n');
    });
    const [result, pages] = output.trim().split(' ').map(Number);
    assert.ok(expected.includes(result), `sync ${today} ${zone}: expected ${expected}, got ${result} after ${pages} page(s)`);
    t.diagnostic(`${today} ${zone} ${stop ? 'interrupt' : 'sync'}: result=${result}, pages=${pages}`);
    return pages;
  }
  const cookie = `rfn_session=${pats.login(pat)}`;
  const session = (cursor = '') => fetch(server.url + (cursor ? `&cursor=${cursor}` : ''), { headers: { cookie } });
  assert.equal((await fetch(server.url)).status, 401);
  const unchanged = guard(t, source.store);
  const local = await readPages(cursor => fetch(server.local + (cursor ? `&cursor=${cursor}` : '')), '');
  // First load from scratch; no reader has yet selected any detail.
  assert.ok(await sync([1]) > 1);
  server.setOnline(false);
  await sync([-1]);
  const initial = replica(path);
  assert.equal(initial.meta.stale, 1);
  verifyInitial(initial);
  server.setOnline(true);
  const full = await readPages(session, '');
  assert.equal(full.length, 2 + 112 + 2 + 1098);
  assert.deepEqual(local, full);
  unchanged();
  change(source);
  const unchangedAfterEdit = guard(t, source.store);
  const delta = await readPages(session, initial.version.cursor);
  const removed = delta.filter(r => r.deleted).map(r => r.type);
  assert.deepEqual(removed.sort(), ['calendar','contact','occurrence']);
  await sync([2], { stop: true });
  const interrupted = replica(path);
  assert.deepEqual(interrupted, initial);
  assert.ok(await sync([1]) > 1);
  const updated = replica(path);
  assert.equal(updated.meta.stale, 0);
  const { contacts, calendars, occurrences } = updated.data;
  assert.deepEqual([contacts.length, calendars.length, occurrences.length], [221, 1, 1097]);
  assert.equal(contacts.filter(c => c.name === 'Added').length, 110);
  assert.ok(!contacts.some(c => c.name === 'Remove'));
  assert.ok(initial.data.contacts.some(c => c.id === contacts.find(c => c.name === 'Edited').id));
  const moved = initial.data.occurrences.find(o => o.title === 'Moved');
  assert.equal(occurrences.find(o => o.id === moved.id).start_time, '12:30');
  assert.ok(!occurrences.some(o => o.title === 'Span'));
  for (let retry = 0; retry < 2; ++retry) {
    assert.equal(await sync([0]), 1);
    const repeated = replica(path);
    assert.equal(repeated.meta.revision, updated.meta.revision);
    assert.deepEqual(repeated.data, updated.data);
  }
  const fresh = join(home, 'fresh.db');
  assert.equal(await sync([1], { file: fresh }), 14);
  assert.deepEqual(replica(fresh).data, updated.data);
  const beforeRoll = replica(path);
  assert.equal(await sync([1], { today: '2028-03-01' }), 1, 'same-zone rollover should transfer one delta page');
  const rolled = replica(path);
  assert.deepEqual([rolled.meta.first_day, rolled.meta.last_day], ['2027-03-01','2030-03-01']);
  assert.ok(rolled.data.occurrences.every(o => o.last_day >= '2027-03-01'));
  assert.ok(rolled.data.occurrences.some(o => o.title === 'After'));
  const spanning = occurrences.find(o => o.title === 'Last');
  assert.deepEqual(rolled.data.occurrences.find(o => o.id === spanning.id), spanning);
  assert.deepEqual(rolled.data.contacts, beforeRoll.data.contacts);
  const leaving = occurrences.find(o => o.last_day === '2027-02-28' && o.id !== spanning.id);
  const rollUrl = new URL(server.url);
  rollUrl.searchParams.set('from', '2027-03-01');
  rollUrl.searchParams.set('until', '2030-03-02');
  const rollDelta = await readPages(cursor => {
    rollUrl.searchParams.set('cursor', cursor);
    return fetch(rollUrl, { headers: { cookie } });
  }, beforeRoll.version.cursor);
  assert.ok(rollDelta.some(r => r.id === leaving.id && r.deleted));
  assert.ok(rollDelta.some(r => r.title === 'After' && !r.deleted));
  assert.ok(await sync([1], { today: '2028-03-01', zone: 'Asia/Tokyo' }) > 1);
  const tokyo = replica(path);
  assert.equal(tokyo.meta.zone, 'Asia/Tokyo');
  assert.equal(tokyo.data.occurrences.find(o => o.id === moved.id).first_day, '2028-03-13');
  allowed = [];
  await pats.refresh();
  assert.equal((await session()).status, 401);
  await sync([-3]);
  const lost = replica(path);
  assert.equal(lost.meta.ready, 0);
  assert.ok(Object.values(lost.data).every(rows => !rows.length));
  unchangedAfterEdit();
});
// @relation(RF-SWT-BUNK-E2E, scope=range_end, role=Test)
