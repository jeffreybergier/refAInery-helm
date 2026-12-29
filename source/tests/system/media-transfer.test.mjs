import assert from 'node:assert/strict';
import test from 'node:test';
import { assembled } from '../../../../refAInery-rec/tests/assembled.mjs';
import { withBrowser, match } from './browser.mjs';

// Flat playlist metadata can identify a video without proving availability.
// @relation(RF-SWT-MEDIA-HELM-004, RF-SWT-MEDIA-HELM-008, scope=line, role=Test)
test('unknown video availability offers both downloads and only dispatches on click', { timeout: 60000 }, async () => {
  const rows = [
    {type:'status', kind:'sync', state:'current', lastAttemptAt:null, lastSuccessAt:null, nextEligibleAt:null,
      failure:null, historyEpoch:0, completeBytes:0, incompleteBytes:0},
    {type:'playlist', id:'ytp_list', kind:'playlist', title:'Flat list', artworkId:null,
      entryCount:1, downloadedCount:0, syncState:'current'},
    {type:'video', id:'ytv_item', title:'Flat video', channel:null, durationMs:60000, publishedAt:null,
      artworkId:null, availability:'unknown', file:null, view:{version:0, viewed:false, completed:false, positionMs:null}},
    {type:'entry', id:'yte_entry', playlistId:'ytp_list', ordinal:0, videoId:'ytv_item', availability:'unknown', title:'Flat video'},
  ];
  const transfers = [];
  const rec = {async callModule(role, method, input) {
    if (method === 'rec.catalog') return {result:{cursor:null, next:null, rows}};
    if (method === 'rec.control' || method === 'rec.file') transfers.push([method, input.action, input.id]);
    if (method === 'rec.control') return {result:{...input, outcome:'accepted', jobId:'rcj_item', viewVersion:null, historyEpoch:null}};
    return {status:404};
  }};
  await withBrowser(async ({driver:d}) => {
    await d.resize(320);
    for (const target of ['REC', 'YouTube', 'Flat list', 'Flat video']) await d.click(target);
    await d.label('Source availability unknown');
    await d.label('Download on REC');
    const screen = await d.label('Download to This Device');
    assert.ok(!match(screen, 'Play from start'));
    assert.deepEqual(transfers, []);
    await d.click('Download on REC');
    await d.wait(() => transfers.length > 0, 'explicit REC download');
    assert.deepEqual(transfers, [['rec.control', 'download', 'ytv_item']]);
  }, {rec});
});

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
