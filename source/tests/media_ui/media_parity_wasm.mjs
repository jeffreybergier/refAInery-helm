// Execute the real C/JS adapter, player and lease code under Node. Only
// IndexedDB read requests and the media element (decoder/OS) are simulated.
import assert from 'node:assert/strict';
import { pathToFileURL } from 'node:url';
import { resolve } from 'node:path';
import { installMedia } from '../../web/media-bridge.mjs';

const rows = new Map([
  ['long', {mime: 'audio/wav', duration: 600}],
  ['short', {mime: 'video/mp4', duration: 2}],
]);
const scope = 'parity-fixture';
const reads = [];
let video;
class Video extends EventTarget {
  style = {};
  currentTime = 0;
  playbackRate = 1;
  paused = true;
  seeking = false;
  set src(url) {
    // Blob identity and length already passed through the real lease checks.
    assert.match(url, /^blob:/);
    this.duration = rows.get(reads.at(-1)).duration;
    queueMicrotask(() => this.dispatchEvent(new Event('loadedmetadata')));
  }
  play() { this.paused = false; return Promise.resolve(); }
  pause() {
    if (this.paused) return;
    this.paused = true;
    queueMicrotask(() => this.dispatchEvent(new Event('pause')));
  }
  removeAttribute(name) { assert.equal(name, 'src'); }
  load() { this.currentTime = 0; }
  remove() { video = null; }
}
const document = Object.assign(new EventTarget(), {
  hidden: false, createElement: tag => { assert.equal(tag, 'video'); return new Video(); },
});
function request(result) {
  const req = {result};
  queueMicrotask(() => req.onsuccess());
  return req;
}
const indexedDB = {
  open(name,version) {
    assert.equal(name,'helm-media-v1-' + scope);
    assert.equal(version,1);
    return request({
      close() {},
      transaction(tables) {
        assert.deepEqual(tables,['copies','chunks']);
        const tx = {
          abort() { queueMicrotask(() => tx.onabort()); },
          objectStore(table) {
            return {get(key) {
              const parts = table === 'chunks' ? key[0] : key;
              const [, item, , , revision] = parts;
              assert.deepEqual(parts,['rec',item,'rec','fixture',revision]);
              const row = rows.get(item);
              assert.ok(row);
              if (table === 'copies') {
                reads.push(item);
                if (revision === 'unpublished') return request(undefined);
                assert.equal(revision,'revision');
                return request({mime: row.mime, bytes: 4n, total: 4n, complete: true, packed: true});
              }
              assert.deepEqual(key,[parts,'']);
              const req = request(new Blob(['test'],{type: row.mime}));
              queueMicrotask(() => tx.oncomplete());
              return req;
            }};
          },
        };
        return tx;
      },
    });
  },
};
for (const [name,value] of Object.entries({indexedDB,document,navigator: {}}))
  Object.defineProperty(globalThis,name,{value,configurable: true});

const {default: createModule} = await import(pathToFileURL(resolve(process.argv[2])).href);
const module = await createModule({noInitialRun: true, nocContext: {cacheScope: scope},
  canvas: {parentElement: {}, width: 320, height: 480, after(element) { video = element; }}});
installMedia(module,module.UTF8ToString);
assert.equal(await module.ccall('main','number',[],[],{async: true}),0);
assert.deepEqual(reads,['long','short','short','short']);
assert.equal(video,null,'closing the shared session releases the browser element');
console.log('PASS: WASM ABI and real JS lease/transport with simulated platform APIs');
