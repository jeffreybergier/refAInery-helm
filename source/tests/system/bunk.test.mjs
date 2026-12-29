import assert from 'node:assert/strict';
import test from 'node:test';
import { services } from './services.mjs';

test('BUNK fixture: scoped reads work until PAT revocation; anonymous and mismatched scopes are refused', async () => {
  let reads = 0;
  const f = await services({bunk:async () => { reads++; return []; }});
  try {
    const path='api/bunk/sync?from=2027-02-28&until=2030-03-01&zone=Asia%2FTokyo';
    assert.equal((await fetch(f.protectedUrl+path)).status,401);
    const context=await (await fetch(f.url+'api/context')).json();
    assert.equal(context.bunk,true);
    const scoped = scope => fetch(f.url+path,{headers:{'X-RefAInery-Cache-Scope':scope}});
    assert.equal((await scoped('0'.repeat(64))).status,401);
    assert.equal(reads,0);
    const sync = await scoped(context.cacheScope);
    assert.equal(sync.status,200);
    assert.equal(reads,1);
    assert.equal((await fetch(f.protectedUrl+'api/context')).status,401);

    await f.revokeBunkPat();
    assert.equal((await fetch(f.url+'api/context')).status,401);
    const revoked = await scoped(context.cacheScope);
    assert.equal(revoked.status,401);
    assert.doesNotMatch(await revoked.text(),/"rows"/);
    assert.equal(reads,1,'revoked session must not reach the fixture reader');
  } finally { await f.close(); }
});
