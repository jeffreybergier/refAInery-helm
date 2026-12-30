import assert from 'node:assert/strict';
import test from 'node:test';
import { execFileSync } from 'node:child_process';
import { assembled } from '../../../../refAInery-rec/tests/assembled.mjs';
import { withBrowser, match } from './browser.mjs';
import { solidPng } from '../../../scripts/synthetic-hub.mjs';

test('Home sync fills the visual cache before browsing a playlist larger than RAM slots', {timeout:60000}, async()=>{
  const rgb=[24,197,235], data=solidPng(rgb).toString('base64');
  const videos=Array.from({length:24},(_,i)=>{
    const n=String(i).padStart(2,'0');
    return {type:'video',id:`ytv_${n}`,title:`Clip ${n}`,channel:null,durationMs:60000,publishedAt:null,
      artworkId:`rca_${n}`,availability:'available',file:null,view:{version:0,viewed:false,completed:false,positionMs:null}};
  });
  const rows=[{type:'status',kind:'sync',state:'current',lastAttemptAt:null,lastSuccessAt:null,nextEligibleAt:null,
    failure:null,historyEpoch:0,completeBytes:0,incompleteBytes:0},
    {type:'playlist',id:'ytp_test',kind:'playlist',title:'Cached list',artworkId:'rca_cover',
      entryCount:videos.length,downloadedCount:0,syncState:'current'},...videos,
    ...videos.map((v,ordinal)=>({type:'entry',id:`yte_${ordinal}`,playlistId:'ytp_test',ordinal,
      videoId:v.id,availability:v.availability,title:v.title}))];
  const requests=[], effects=[];
  let offline=false;
  const rec={async callModule(role,method,input){
    if (method==='rec.catalog') return offline ? {status:503} : {result:{cursor:null,next:null,rows}};
    if (method==='rec.artwork') {
      requests.push(input.id);
      return {result:{id:input.id,mime:'image/png',data}};
    }
    if (method==='rec.file' || method==='rec.control') effects.push(method);
    return {status:404};
  }};
  await withBrowser(async ({driver:d})=>{
    await d.resize(320,480);
    await d.wait(()=>requests.length>=25,'all artwork fetched on Home');
    assert.equal(new Set(requests).size,25);
    await d.click('Sync Status');
    await d.label('25 cached');
    await d.click('Sync Now');
    await d.click('Done');
    for (const title of ['REC','YouTube','Cached list']) await d.click(title);
    const painted=()=>d.wait(async()=>await d.count(rgb)>300,'cached thumbnails painted');
    await d.label('Clip 00');
    await painted();
    for (let i=0;i<6;i++) { await d.raw({x:100,y:180,wheel:100,frames:6}); await painted(); }
    await d.label('Clip 23');
    await d.raw({x:100,y:180,wheel:-100,frames:48});
    await d.label('Clip 00');
    await painted();
    offline=true;
    await d.reload();
    await d.resize(320,480);
    for (const title of ['REC','YouTube','Cached list']) await d.click(title);
    await d.label('Clip 00');
    await painted();
    assert.equal(requests.length,25);
    assert.deepEqual(effects,[]);
  },{rec});
});

// Flat playlist metadata can identify a video without proving availability.
// @relation(RF-SWT-MEDIA-HELM-004, RF-SWT-MEDIA-HELM-008, scope=line, role=Test)
test('playlist downloads only the selected video after explicit confirmation', { timeout: 60000 }, async () => {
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
    if (method === 'rec.control') {
      rows.splice(1, 0, {type:'status', kind:'job', id:'rcj_item', videoId:'ytv_item', state:'downloading',
        bytes:1, total:4, etaSeconds:30, failure:null, updatedAt:'2026-01-01T00:00:00.000Z'});
      return {result:{...input, outcome:'accepted', jobId:'rcj_item', viewVersion:null, historyEpoch:null}};
    }
    return {status:404};
  }};
  await withBrowser(async ({driver:d}) => {
    await d.resize(320);
    for (const target of ['REC', 'YouTube', 'Flat list']) await d.click(target);
    const list = await d.label('Flat video');
    assert.ok(!match(list, /Download confirmed playlist|Next page|Play downloaded/));
    await d.click('Flat video');
    const screen = await d.label('Download video?');
    assert.equal(screen.leaf, list.leaf);
    await d.click('Cancel');
    await d.wait(s => !match(s, 'Download video?'), 'dismissed without downloading');
    assert.deepEqual(transfers, []);
    await d.click('Flat video');
    await d.click('Download');
    await d.wait(() => transfers.length > 0, 'explicit REC download');
    await d.click('Flat video');
    await d.label('Cancel download?');
    await d.click('Cancel Download');
    await d.wait(s => !match(s, 'Cancel download?'), 'cancelled locally');
    await d.click('Flat video');
    await d.label('Download video?');
    assert.deepEqual(transfers, [['rec.control', 'download', 'ytv_item']]);
  }, {rec});
});

// @relation(RF-SWT-MEDIA-HELM-016, RF-SWT-MEDIA-HELM-017, RF-SWT-MEDIA-HELM-019, RF-SWT-MEDIA-HELM-020, scope=line, role=Test)
for (const seconds of [480,481]) test(`paused video: ${seconds}s toolbar, speed menu and same-session return`, { timeout: 60000 }, async () => {
  const bytes = execFileSync('ffmpeg', ['-nostdin','-v','error','-f','lavfi','-i','color=blue:s=160x90:r=8',
    '-t',String(seconds),'-c:v','libx264','-profile:v','baseline','-movflags','frag_keyframe+empty_moov','-f','mp4','-']);
  const file = {id:'rcf_blue', revision:'rv_blue', total:bytes.length, mime:'video/mp4'};
  const rows = [
    {type:'status', kind:'sync', state:'current', lastAttemptAt:null, lastSuccessAt:null, nextEligibleAt:null,
      failure:null, historyEpoch:0, completeBytes:bytes.length, incompleteBytes:0},
    {type:'video', id:'ytv_blue', title:'Blue fixture', channel:null, durationMs:seconds*1000, publishedAt:null,
      artworkId:null, availability:'available', file, view:{version:0, viewed:false, completed:false, positionMs:null}},
  ];
  const rec = {async callModule(role, method, input) {
    if (method === 'rec.catalog') return {result:{cursor:null, next:null, rows}};
    if (method === 'rec.file') return {result:{...input, total:bytes.length,
      data:bytes.subarray(input.offset,input.offset+input.length).toString('base64')}};
    return {status:404};
  }};
  await withBrowser(async ({driver:d}) => {
    await d.resize(320);
    for (const target of ['REC','Downloads','On REC','Blue fixture','Download to This Device']) await d.click(target);
    const before = await d.label('Play from start');
    assert.ok(!match(before,'Now Playing','controls'));
    await d.click('Play from start');
    await d.click('Pause');
    const pausedScreen = await d.wait(s => match(s,'Play','controls') && match(s,'1×','controls'), 'paused toolbar');
    const [back,next] = seconds > 480 ? ['Back 30 seconds','Forward 60 seconds'] : ['Previous item','Next item'];
    const controls = [back,'Playback position',next,'1×','Play'].map(t => match(pausedScreen,t,'controls'));
    assert.ok(!match(pausedScreen,seconds > 480 ? /^(Previous|Next) item$/ : /seconds$/,'controls'));
    if (seconds > 480) {
      await d.click(next);
      await d.wait(async () => await d.read('document.querySelector("video[src]").currentTime >= 60'), 'seek forward 60s');
      await d.click(back);
      await d.wait(async () => await d.read('document.querySelector("video[src]").currentTime < 35'), 'seek back 30s');
    }
    assert.ok(controls.every(c => c && c.y === controls[0].y));
    assert.ok(controls.slice(1).every((c,i) => controls[i].x + controls[i].w <= c.x));
    assert.ok(!match(pausedScreen,/^\d+:\d\d$|^\d+ \/ \d+$/));
    await d.click('1×');
    const menu = await d.label('1.25×');
    assert.ok(match(menu,'1×','controls').selected && match(menu,'3×','controls'));
    if (process.env.HELM_CAPTURE_TOOLBAR) await (await import('node:fs/promises')).writeFile(`build/player-menu-${seconds}.png`,(await d.capture()).png);
    await d.click('1.25×');
    await d.wait(s => !match(s,'3×','controls') && match(s,'1.25×','controls'), 'speed applied and menu dismissed');
    const transport = () => d.read('(() => {const v=document.querySelector("video[src]");return [v.paused,v.currentTime,v.playbackRate]})()');
    // The stage must be transparent for the live video below the SDL canvas.
    assert.equal(await d.read('(() => {const c=document.querySelector("#helm-frame");return c.getContext("2d").getImageData(c.width/2,c.height/2,1,1).data[3]})()'), 0);
    const paused = await transport();
    assert.ok(paused[0] && paused[1] > 0 && paused[2] === 1.25);
    await d.click('Done');
    const after = await d.wait(s => match(s,'Now Playing','controls') && !match(s,'Done','controls'), 'global return to paused video');
    const now = match(after,'Now Playing','controls');
    assert.ok(match(after,'Sync Status','controls').x < now.x && now.x < match(after,/^Use /,'controls').x);
    assert.equal(match(after,'Play from start').y,match(before,'Play from start').y);
    await d.click('Now Playing');
    await d.label('1.25×');
    assert.deepEqual(await transport(), paused);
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
