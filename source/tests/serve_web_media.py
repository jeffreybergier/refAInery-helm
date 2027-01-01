"""Serve isolated browser media tests. Run from the HELM worktree root."""

from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import sys
import time

PAGE = b"""<!doctype html>
<meta charset="utf-8">
<title>HELM browser media adapter tests</title>
<p id="status">Running</p>
<canvas></canvas>
<script type="module">
import { testStorage, testHTTP, testPlayer } from '/source/tests/web_media.test.mjs';
import { installMedia } from '/source/web/media-bridge.mjs';

const status = document.querySelector('#status');
let failed = false;
const fail = error => {
  failed = true;
  status.textContent = 'FAIL: ' + (error?.code ?? '') + ' ' + (error?.stack ?? error);
};
window.addEventListener('error', event => fail(event.error ?? event.message));
window.addEventListener('unhandledrejection', event => fail(event.reason));
const activate = label => play => new Promise((resolve, reject) => {
  const button = document.createElement('button');
  button.textContent = label;
  button.onclick = () => {
    button.remove();
    try { play(); resolve(); } catch (error) { reject(error); }
  };
  document.body.append(button);
});
try {
  await testStorage(activate('Play large local fixture'));
  await testHTTP();
  await testPlayer(activate('Play local fixture'));
  let progress = 0;
  const done = () => { if (++progress === 2 && !failed) status.textContent = 'PASS: browser JS and WASM ABI'; };
  const scope = 'abi-' + crypto.randomUUID();
  window.Module = {
    canvas: document.querySelector('canvas'),
    nocContext: {cacheScope: scope},
    abiDone: done, workerDone: done,
    onAbort: fail,
    preRun: [() => installMedia(Module, Module.UTF8ToString)],
  };
  const wasm = document.createElement('script');
  wasm.src = '/build/media-abi/abi.js';
  wasm.onerror = () => fail('could not load the WASM ABI fixture');
  document.head.append(wasm);
} catch (error) { fail(error); }
</script>
"""


PODCAST_PAGE = b"""<!doctype html>
<meta charset="utf-8">
<title>HELM podcast platform test</title>
<p id="status">Running</p>
<script type="module">
import {testPodcastPlatform} from '/source/tests/web_podcast.test.mjs';
const status = document.getElementById('status');
try {
  await testPodcastPlatform(play => new Promise((resolve, reject) => {
    const button = document.createElement('button');
    button.textContent = 'Play synthetic podcast';
    button.onclick = () => {
      button.remove();
      try { play(); resolve(); } catch (error) { reject(error); }
    };
    document.body.append(button);
  }));
  status.textContent = 'PASS: podcast OPFS, playback, rates, EOF and memory release';
} catch (error) { status.textContent = 'FAIL: ' + (error?.stack ?? error); }
</script>
"""


class Handler(SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
        self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
        self.send_header('Cache-Control', 'no-store')
        super().end_headers()

    def do_GET(self):
        if self.path in ('/', '/podcasts'):
            self.send_response(200)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.end_headers()
            self.wfile.write(PODCAST_PAGE if self.path == '/podcasts' else PAGE)
        elif self.path in ('/api/file', '/api/slow'):
            self.send_response(206)
            self.send_header('Content-Type', 'audio/wav')
            self.send_header('Content-Range', 'bytes 0-1/4')
            self.send_header('ETag', '"rev"')
            self.send_header('Content-Length', '2')
            self.end_headers()
            if self.path == '/api/slow':
                time.sleep(2)
            try:
                self.wfile.write(b'ok')
            except (BrokenPipeError, ConnectionResetError):
                pass
        elif self.path in {
            '/source/web/media-bridge.mjs', '/source/web/media-http.mjs',
            '/source/web/media-player.mjs', '/source/web/media-storage.mjs',
            '/source/web/noc-protocol.mjs',
            '/source/tests/web_media.test.mjs', '/source/tests/web_podcast.test.mjs',
            '/build/media-abi/abi.js',
            '/build/media-abi/abi.wasm',
        }:
            super().do_GET()
        else:
            self.send_error(404)


if __name__ == '__main__':
    with ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), Handler) as server:
        server.serve_forever()
