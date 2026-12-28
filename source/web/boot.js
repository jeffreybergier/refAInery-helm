'use strict';

var Module = {
  canvas: document.getElementById('canvas'),
  nocEnabled: location.pathname === '/',
  nocRevoked: false,
  nocUnauthorized() {
    this.nocRevoked = true;
    this.editing(null);
    this.canvas.hidden = true;
    document.getElementById('status').textContent = 'Your NOC session is no longer authorized.';
    document.getElementById('sign-in').hidden = false;
  },
  storageError(message = 'Could not save HELM data. Check browser storage, then reload.') {
    this.nocRevoked = true;
    this.editing(null);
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
      const response = await fetch('/api/context', { credentials: 'same-origin', redirect: 'error', cache: 'no-store', signal: AbortSignal.timeout(8000) });
      if ([401, 403].includes(response.status)) { Module.nocUnauthorized(); return; }
      if (!response.ok) { Module.storageError('NOC unavailable. Reconnect and reload.'); return; }
      const context = await response.json();
      const { mountCache } = await import('./noc-storage.mjs');
      Module.flushCache = await mountCache(Module.FS, context.cacheScope, () => Module.storageError(), () => Module.retryQuota());
      Module.nocContext = context;
      const { installMedia } = await import('./media-bridge.mjs');
      installMedia(Module, Module.UTF8ToString);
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
  editing(draft, x, y, w, h, viewportWidth, viewportHeight, color, limit, search) {
    if (draft == null || this.nocRevoked) {
      if (this.field) {
        this.field.remove();
        this.field = null;
        this.canvas.focus({preventScroll: true});
      }
      return;
    }
    // A mode change needs a new undo stack, composition and byte limit.
    if (this.field && (this.field.searchMode !== search || this.field.byteLimit !== limit)) {
      const previous = this.field;
      this.field = null;
      previous.remove();
    }
    const fresh = !this.field;
    const field = this.field ??= this.createEditor(limit, search);
    const sx = 100 / viewportWidth, sy = 100 / viewportHeight;
    Object.assign(field.style, {
      left: `${(x + 3) * sx}%`, top: `${(y + 3) * sy}%`,
      width: `${(w - 6) * sx}%`, height: `${(h - 6) * sy}%`,
      color: `#${color.toString(16).padStart(6, '0')}`,
    });
    // Repainting the canvas must not reset native selection, undo or scroll.
    if (!field.composing && field.value !== draft) {
      field.value = field.committed = draft;
      field.setSelectionRange(draft.length, draft.length);
      field.scrollTop = field.scrollHeight;
    }
    if (fresh) field.focus({preventScroll: true});
  },
  createEditor(limit, search) {
    const field = document.createElement(search ? 'input' : 'textarea');
    field.searchMode = search;
    field.byteLimit = limit;
    if (search) {
      field.placeholder = 'Search sessions';
      field.enterKeyHint = 'search';
    }
    field.committed = '';
    field.className = 'ime';
    field.setAttribute('aria-label', search ? field.placeholder : 'Composer input');
    field.autocomplete = 'off';
    field.spellcheck = false;
    const encoder = new TextEncoder();
    const commit = () => {
      if (this.nocRevoked || field !== this.field || this.canvas.hidden) return;
      const bytes = encoder.encode(field.value);
      if (bytes.length <= limit) this.HEAPU8.set(bytes, this._rf_browser_buffer());
      if (this._rf_browser_input(0, bytes.length)) field.committed = field.value;
      else field.value = field.committed;
    };
    field.addEventListener('compositionstart', () => {
      field.composing = true;
      this._rf_browser_input(1, 0);
    });
    field.addEventListener('compositionend', () => {
      field.composing = false;
      commit();
    });
    field.oninput = e => { if (!field.composing && !e.isComposing) commit(); };
    this.canvas.parentElement.append(field);
    return field;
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
      'Could not start refAInery.' :
      'HELM needs the same-origin isolation headers from its host.';
  },
};

// Keep SDL's global keyboard listeners from editing the same text twice.
// Let Firefox handle selection, clipboard, undo, Enter and IME confirmation.
for (const type of ['keydown', 'keypress', 'keyup']) window.addEventListener(type, e => {
  if (e.target !== Module.field) return;
  const composing = e.isComposing || Module.field.composing || e.keyCode === 229;
  if (!composing && e.key === 'Escape') return;
  e.stopImmediatePropagation();
  if (!composing && e.key === 'Enter' && (e.ctrlKey || e.metaKey)) {
    e.preventDefault();
    if (type === 'keydown' && !Module.field.searchMode && !e.repeat && !Module.canvas.hidden) Module._rf_browser_submit();
  }
}, true);
