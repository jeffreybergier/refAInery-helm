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
  storageError(message = 'Could not save HELM data. Check browser storage, then reload.') {
    this.nocRevoked = true;
    this.canvas.hidden = true;
    document.getElementById('status').textContent = message;
  },
  preRun: [() => {
    if (!Module.nocEnabled) return;
    Module.addRunDependency('helm-context');
    // Fail closed: never show a cached account before verifying the session.
    (async () => {
      const response = await fetch('/helm/context', { credentials: 'same-origin', redirect: 'error', cache: 'no-store', signal: AbortSignal.timeout(8000) });
      if (!response.ok) { Module.nocUnauthorized(); return; }
      const context = await response.json();
      const { mountCache } = await import('./noc-storage.mjs');
      Module.flushCache = await mountCache(Module.FS, context.cacheScope, () => Module.storageError());
      Module.nocContext = context;
      Module.removeRunDependency('helm-context');
    })().catch(error => Module.storageError(error.message === 'already open' ?
      'HELM is open in another tab. Close it and reload.' : 'Cannot open HELM. Check your connection and browser storage, then reload.'));
  }],
  nocRequest(path, body, limit, mailbox, json, intent) {
    import('./noc-worker.mjs').then(
      bridge => bridge.request(this, path, body, limit, mailbox, json, intent),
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
      'HELM needs the same-origin isolation headers from its host.';
  },
};
