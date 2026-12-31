// HTTPS probe: authenticated listener only. No upstream modules or local bypass.
import { readFile } from 'node:fs/promises';
import { channel } from 'node:diagnostics_channel';
import { pathToFileURL } from 'node:url';
import { resolve, dirname } from 'node:path';
import { syntheticHub } from './synthetic-hub.mjs';

const [noc, keyFile, certFile, portValue] = process.argv.slice(2);
const port = Number(portValue);
if (!Number.isInteger(port) || port < 1024 || port > 65535 || port === 8000) process.exit(2);
const token = (await readFile('/dev/stdin', 'utf8')).trim();
if (!/^rfn_[0-9a-f]{64}$/.test(token)) process.exit(2);
const load = file => import(pathToFileURL(resolve(noc, 'source', file)));
const { createPatStore } = await load('pats.js');
const { listenForWeb } = await load('web.js');
const pats = createPatStore(() => [token]);
await pats.refresh();
const markers = { prompt:'prompt effect', reject:'MESS reject', effect:'MESS effect', lookup:'status lookup' };
const fixture = await syntheticHub({ noc, directory:dirname(keyFile), slowAck:process.env.HELM_FIXTURE_SLOW_ACK === '1',
  record({kind}) { if (markers[kind]) console.log('Fixture ' + markers[kind]); } });
process.on('SIGHUP', fixture.update);
// Consecutive authenticated GETs from the native probe should share TLS.
const seen = new WeakSet();
channel('http.server.request.start').subscribe(({ request }) => {
  if (request.url !== '/api/status') return;
  if (seen.has(request.socket)) console.log('Fixture reused status connection');
  seen.add(request.socket);
});
const listener = await listenForWeb({
  host: '127.0.0.1', port, pats, hub:fixture.hub,
  tls: { key: await readFile(keyFile), cert: await readFile(certFile) },
});
console.log(`Fixture ready on loopback port ${listener.port}`);
process.on('SIGTERM', async () => { await listener.close(); pats.close(); fixture.close(); });
