import assert from 'node:assert/strict';
import test from 'node:test';
import { assembled } from '../../../../refAInery-rec/tests/assembled.mjs';
import { withBrowser, match } from './browser.mjs';

// This fixture publishes four non-playback bytes through REC's library. The real
// REC child, NOC HTTP routes, SDL worker and IndexedDB all handle the transfer.
// @relation(RF-SWT-MEDIA-HELM-008, scope=line, role=Test)
test('connected HELM transfers the retained REC fixture only after explicit download', { timeout: 60000 }, async t => {
  const rec = await assembled(undefined, { mediaFixture: true });
  t.after(rec.close);
  const pulls = [];
  const hub = {
    async callModule(role, method, input, options) {
      const reply = await rec.hub.callModule(role, method, input, options);
      if (method === 'rec.file') pulls.push({ offset: input.offset, length: input.length, data: reply.result?.data });
      return reply;
    },
  };
  await withBrowser(async ({ driver: d }) => {
    await d.resize(320);
    await d.click('REC');
    await d.click('Downloads');
    await d.click('On REC');
    await d.click('Fixture');
    const action = 'Download to This Device';
    const before = await d.label(action);
    assert.ok(!match(before, 'Play from start'));
    assert.equal(await d.read('document.querySelectorAll("video[src]").length'), 0);
    assert.deepEqual(pulls, []);
    await d.click(action);
    await d.label('Play from start');
    assert.deepEqual(pulls, [{ offset: 0, length: 4, data: Buffer.from('abcd').toString('base64') }]);
    assert.equal(await d.read('document.querySelectorAll("video[src]").length'), 0);
  }, { rec: hub });
});
