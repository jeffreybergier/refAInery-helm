import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { mkdir, readFile, readdir, writeFile } from 'node:fs/promises';
import { join, resolve } from 'node:path';
import { withBrowser } from './browser.mjs';
import { build, root } from './services.mjs';
import { validate, report, json } from './evidence.mjs';
import { scenarios } from './scenarios.mjs';

const spec = resolve(root,'../refAInery-spec/requirements');
const known = new Set();
for (const file of await readdir(spec)) if (file.endsWith('.sdoc')) {
  const text = await readFile(join(spec,file),'utf8');
  for (const [,uid] of text.matchAll(/^UID: (RF-(?:SYS|SW)-[\w-]+)$/gm)) known.add(uid);
}
validate(scenarios, known);
const args = process.argv.slice(2);
if (args[0] === '--list') {
  for (const c of scenarios) console.log(c.id, c.title, c.requirements.join(', '));
  process.exit(0);
}
const cases = args.length ? scenarios.filter(c=>args.includes(c.id)) : scenarios;
assert.ok(!args.length || cases.length === args.length, 'unknown or duplicated scenario; see --list');
const started = new Date().toISOString();
const dir = join(root,'build/system-tests',started.replaceAll(':','-'));
const git = (cwd,...args) => execFileSync('git',args,{cwd,encoding:'utf8'}).trim();
const environment = {platform:'wasm', started, node:process.version, build:{}, repositories:{}};
for (const repo of ['helm','noc','mess','spec']) {
  const path = resolve(root,'../refAInery-'+repo);
  environment.repositories[repo] = {head:git(path,'rev-parse','HEAD'), dirty:!!git(path,'status','--porcelain')};
}
for (const file of ['helm.js','helm.wasm','boot.js','helm.css','index.html','noc-worker.mjs','noc-storage.mjs','noc-protocol.mjs',
  'media-bridge.mjs','media-http.mjs','media-player.mjs','media-storage.mjs']) {
  const content = await readFile(join(build,file));
  if (file === 'boot.js') assert.ok(content.includes('helm-frame'), 'build the instrumented WASM target first');
  if (file === 'noc-storage.mjs') assert.ok(content.includes('helm-system-'), 'missing per-tab storage isolation');
  if (file === 'media-storage.mjs') assert.ok(content.includes('helm-media-system-'), 'missing per-tab media isolation');
  environment.build[file] = createHash('sha256').update(content).digest('hex');
}
await mkdir(dir,{recursive:true,mode:0o700});
console.log(dir);
const results = cases.map(({run,options,...item})=>({...item,status:'not-run',ms:0,files:[]}));
await report(dir,results,environment);
for (const [i,c] of cases.entries()) {
  const result = results[i], begin = Date.now(), folder = join(dir,c.id);
  await mkdir(folder);
  try {
    await withBrowser(async ({driver,fixture}) => {
      const initial = await driver.state();
      environment.chromium = initial.browser;
      environment.devicePixelRatio = initial.dpr;
      let n = 0;
      const capture = async name => {
        const file = `${String(++n).padStart(2,'0')}-${name}`;
        const {state, png} = await driver.capture();
        await json(folder,file+'.json',state);
        await writeFile(join(folder,file+'.png'),png);
      };
      try {
        await capture('start');
        const checks = driver.log.length;
        await c.run({driver,fixture,capture});
        assert.ok(driver.log.length > checks,'scenario did not observe the UI');
        await capture('end');
      } catch (e) {
        await capture('failure').catch(() => {});
        throw e;
      } finally {
        await json(folder,'client-events.json',driver.log);
        await json(folder,'server-events.json',fixture.events);
      }
    },c.options);
    result.status = 'passed';
  } catch (e) {
    result.status = 'failed'; result.error = e.stack;
    process.exitCode = 1;
  }
  result.ms = Date.now()-begin;
  result.files = (await readdir(folder)).sort();
  console.log(result.status,c.id,c.title,result.ms,'ms',result.error || '');
  // Preserve completed cases and distinguish an interrupted run from a pass.
  await report(dir,results,environment);
}
console.log(`${results.filter(c=>c.status==='passed').length}/${cases.length} passed · ${join(dir,'report.html')}`);
