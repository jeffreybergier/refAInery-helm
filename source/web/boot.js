'use strict';

var Module = {
  canvas: document.getElementById('canvas'),
  nocEnabled: location.pathname === '/helm/',
  nocRevoked: false,
  nocUnauthorized() {
    this.nocRevoked = true;
    this.canvas.hidden = true;
    document.getElementById('status').textContent = 'Your NOC session is no longer authorized.';
    document.getElementById('sign-in').hidden = false;
  },
  preRun: [() => {
    if (!Module.nocEnabled) return;
    Module.addRunDependency('helm-context');
    fetch('/helm/context', { credentials: 'same-origin', redirect: 'error', cache: 'no-store', signal: AbortSignal.timeout(8000) })
      .then(response => response.ok ? response.json() : null)
      .then(context => {
        if (/^[a-f0-9]{64}$/u.test(context?.cacheScope)) Module.nocContext = context;
      }).catch(() => {}).finally(() => Module.removeRunDependency('helm-context'));
  }],
  nocRequest(path, body, limit, mailbox, json) {
    import('./noc-worker.mjs').then(
      bridge => bridge.request(this, path, body, limit, mailbox, json),
      () => {
        document.getElementById('status').textContent = 'Could not start the NOC connection.';
        const slot = mailbox >>> 2;
        Atomics.store(this.HEAP32, slot, 1);
        Atomics.notify(this.HEAP32, slot);
      },
    );
  },
  observeViewport() {
    const viewport = this.canvas.parentElement;
    const resize = () => this._rf_browser_resize(viewport.clientWidth, viewport.clientHeight);
    new ResizeObserver(resize).observe(viewport);
    resize();
  },
  onRuntimeInitialized() { document.getElementById('status').textContent = ''; },
  onAbort() {
    document.getElementById('status').textContent = crossOriginIsolated ?
      'Could not start the Foundry preview.' :
      'The preview needs the same-origin isolation headers from its host.';
  },
};
