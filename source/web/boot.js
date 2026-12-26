'use strict';

var Module = {
  canvas: document.getElementById('canvas'),
  nocEnabled: location.pathname === '/helm/',
  nocRevoked: false,
  nocUnauthorized() {
    this.nocRevoked = true;
    this.editing(false);
    this.canvas.hidden = true;
    document.getElementById('status').textContent = 'Your NOC session is no longer authorized.';
    document.getElementById('sign-in').hidden = false;
  },
  storageError(message = 'Could not save HELM data. Check browser storage, then reload.') {
    this.nocRevoked = true;
    this.canvas.hidden = true;
    document.getElementById('status').textContent = message;
  },
  retryQuota() {
    return new Promise(resolve => {
      const status = document.getElementById('status');
      this.canvas.hidden = true;
      status.textContent = 'Browser storage full. Keep this tab open, free space, then retry. Sending is paused. ';
      const retry = document.createElement('button');
      retry.textContent = 'Retry save';
      retry.onclick = () => {
        if (this.nocRevoked) return;
        status.textContent = '';
        this.canvas.hidden = false;
        resolve();
      };
      status.append(retry);
    });
  },
  preRun: [() => {
    if (!Module.nocEnabled) return;
    Module.addRunDependency('helm-context');
    // Fail closed: never show a cached account before verifying the session.
    (async () => {
      const response = await fetch('/helm/context', { credentials: 'same-origin', redirect: 'error', cache: 'no-store', signal: AbortSignal.timeout(8000) });
      if ([401, 403].includes(response.status)) { Module.nocUnauthorized(); return; }
      if (!response.ok) { Module.storageError('NOC unavailable. Reconnect and reload.'); return; }
      const context = await response.json();
      const { mountCache } = await import('./noc-storage.mjs');
      Module.flushCache = await mountCache(Module.FS, context.cacheScope, () => Module.storageError(), () => Module.retryQuota());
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
  editing(active) {
    if (!active || this.nocRevoked) {
      if (this.field) {
        this.field.remove();
        this.field = null;
        this.canvas.focus({preventScroll: true});
      }
      return;
    }
    if (this.field) { this.field.focus({preventScroll: true}); return; }
    // An input-method target, not a second composer. It never owns a draft.
    const field = this.field = document.createElement('textarea');
    field.className = 'ime';
    field.setAttribute('aria-label', 'Composer input');
    field.autocomplete = 'off';
    field.spellcheck = false;
    const send = (value, preedit = false) => {
      if (this.nocRevoked || field !== this.field || this.canvas.hidden) return;
      const ptr = this._rf_browser_selection();
      if (!ptr) return;
      const bytes = new TextEncoder().encode(value.replaceAll('\r\n', '\n'));
      if (bytes.length <= 3000) this.HEAPU8.set(bytes, ptr);
      this._rf_browser_input(Number(preedit), bytes.length);
    };
    let composing = false;
    field.addEventListener('compositionstart', () => { composing = true; });
    field.addEventListener('compositionupdate', e => send(e.data, true));
    field.addEventListener('compositionend', e => {
      composing = false;
      send(e.data, !e.data); // cancellation must not delete the selection
      field.value = '';
    });
    field.oninput = e => {
      if (!composing && !e.isComposing && e.inputType === 'insertText' && e.data) send(e.data);
      if (!composing) field.value = '';
    };
    field.onpaste = e => {
      e.preventDefault();
      const text = e.clipboardData.getData('text/plain');
      if (text && !composing) send(text);
    };
    field.oncopy = field.oncut = e => {
      e.preventDefault();
      if (composing || this.nocRevoked || this.canvas.hidden) return;
      const ptr = this._rf_browser_selection();
      if (!ptr || !this.HEAPU8[ptr]) return;
      const bytes = this.HEAPU8.subarray(ptr, this.HEAPU8.indexOf(0, ptr));
      e.clipboardData.setData('text/plain', new TextDecoder().decode(bytes));
      if (e.type === 'cut') send('');
    };
    this.canvas.parentElement.append(field);
    field.focus({preventScroll: true});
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

// Let the platform generate input/clipboard events instead of also receiving
// SDL keypress text. Navigation and editor commands still go through SDL.
for (const type of ['keydown', 'keypress']) window.addEventListener(type, e => {
  if (e.target !== Module.field) return;
  const command = e.ctrlKey || e.metaKey;
  if (e.isComposing || e.keyCode === 229 || (command ? /^[cxv]$/i.test(e.key) : e.key.length === 1))
    e.stopImmediatePropagation();
}, true);
