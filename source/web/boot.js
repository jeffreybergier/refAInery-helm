'use strict';

var Module = {
  canvas: document.getElementById('canvas'),
  nocEnabled: location.pathname === '/foundry/',
  onRuntimeInitialized() { document.getElementById('status').textContent = ''; },
  onAbort() {
    document.getElementById('status').textContent = crossOriginIsolated ?
      'Could not start the Foundry preview.' :
      'The preview needs the same-origin isolation headers from its host.';
  },
};

Module.startNoc = function () {
  const status = document.getElementById('status');
  const signIn = document.getElementById('sign-in');
  const states = { cached: 1, current: 2, unavailable: 3 };
  const messages = { cached: 'FLOOR: cached or reconnecting', current: 'FLOOR: current', unavailable: 'NOC unavailable' };
  const call = (name, result, types, args) => Module.ccall(`rf_web_${name}`, result, types, args);
  let worker, scope, saved, pending, last, writeTimer, workspace;
  const workspaceButton = document.getElementById('workspace-toggle');
  const workspaceRoot = document.getElementById('workspace');
  const messagesForWorkspace = new Map(), rpcPending = new Map();
  let requestId = 0;
  workspaceButton.addEventListener('click', async () => {
    if (!workspaceRoot.hidden) {
      workspaceRoot.hidden = true; Module.canvas.hidden = false;
      workspaceButton.textContent = 'Open browser workspace';
      Module.canvas.focus();
      return;
    }
    try {
      if (!workspace) {
        const { makeWorkspace } = await import('./workspace.mjs');
        workspace = makeWorkspace(workspaceRoot, data => new Promise((resolve, reject) => {
          const id = ++requestId;
          const timer = setTimeout(() => { rpcPending.delete(id); reject(new Error('NOC response is unconfirmed.')); }, 65000);
          rpcPending.set(id, { resolve, reject, timer });
          worker.postMessage({ ...data, id, type: 'workspace' });
        }));
        for (const message of messagesForWorkspace.values()) workspace.update(message);
        messagesForWorkspace.clear();
      }
      workspaceRoot.hidden = false; Module.canvas.hidden = true;
      workspaceButton.textContent = 'Show SDL viewport';
      workspace.show();
      workspaceRoot.querySelector('nav button')?.focus();
    } catch { status.textContent = 'Could not start the browser workspace.'; }
  });
  const storageKey = () => `refainery-helm-position:${scope}`;
  function flush() {
    clearTimeout(writeTimer);
    writeTimer = undefined;
    if (!scope || !pending) return;
    try {
      if (pending.key) sessionStorage.setItem(storageKey(), JSON.stringify(pending));
      else sessionStorage.removeItem(storageKey());
    } catch { /* Storage is not required to navigate. */ }
    pending = undefined;
  }
  function remember(key, pos) {
    if (!scope || (last?.key === key && last.pos === pos)) return;
    last = pending = { key, pos };
    if (!writeTimer) writeTimer = setTimeout(flush, 250);
  }
  addEventListener('pagehide', flush);
  Module.selectNoc = key => {
    worker?.postMessage({ type: 'select', key });
    remember(key, 0);
  };
  Module.olderNoc = key => worker?.postMessage({ type: 'older', key });
  Module.rememberNoc = (key, pos) => remember(key, Math.max(0, Math.round(pos)));
  function failed() {
    call('state', null, ['number'], [3]);
    status.textContent = messages.unavailable;
  }
  try { worker = new Worker('noc-worker.mjs', { type: 'module' }); }
  catch { failed(); return; }
  worker.onerror = () => {
    worker.terminate();
    workspaceButton.hidden = true;
    workspaceRoot.hidden = true;
    if (!signIn.hidden) return;
    Module.canvas.hidden = false;
    failed();
  };
  workspaceButton.hidden = false;
  worker.onmessage = ({ data }) => {
    if (data.type === 'workspace-answer') {
      const pending = rpcPending.get(data.id);
      if (pending) {
        rpcPending.delete(data.id); clearTimeout(pending.timer);
        if (data.error) pending.reject(new Error(data.error)); else pending.resolve(data.body);
      }
      return;
    }
    if (workspace) workspace.update(data);
    else if (['scope', 'state', 'workspace-policy', 'workspace-floor'].includes(data.type)) messagesForWorkspace.set(data.type, data);
    switch (data.type) {
      case 'scope':
        scope = data.scope;
        try { saved = JSON.parse(sessionStorage.getItem(storageKey())); } catch { saved = null; }
        break;
      case 'revoked':
        pending = { key: '' };
        flush();
        saved = null;
        call('state', null, ['number'], [4]);
        status.classList.remove('visually-hidden');
        status.textContent = 'Your NOC session is no longer authorized.';
        Module.canvas.hidden = workspaceRoot.hidden = workspaceButton.hidden = true;
        signIn.hidden = false;
        break;
      case 'state':
        Module.canvas.hidden = !workspaceRoot.hidden;
        workspaceButton.hidden = false;
        signIn.hidden = true;
        status.classList.add('visually-hidden');
        status.textContent = messages[data.status];
        call('state', null, ['number'], [states[data.status]]);
        break;
      case 'floor': {
        if (!call('begin', 'number', ['number', 'string', 'number'], [0, '', Number(data.replace)])) break;
        for (const key of data.remove) call('remove', null, ['string'], [key]);
        for (const row of data.rows) call('thread', null, ['string', 'number', 'string'], [row.key, row.modified, row.title]);
        if (!call('end', 'number', ['number', 'number', 'number'], [0, 0, 0])) { failed(); break; }
        for (const row of data.rows) call('title', null, ['string', 'string'], [row.key, row.title]);
        const row = data.replace && saved && data.rows.find(row => row.key === saved.key);
        if (row) {
          const pos = Number.isFinite(saved.pos) ? Math.max(0, saved.pos) : 0;
          saved = null;
          call('restore', null, ['string', 'string', 'number'], [row.key, row.title, pos]);
          remember(row.key, pos);
        }
        break;
      }
      case 'detail':
        if (!call('begin', 'number', ['number', 'string', 'number'], [1, data.key, Number(data.replace)])) break;
        for (const { id, line, name, text } of data.rows)
          call('entry', null, ['string', 'string', 'number', 'string', 'string'], [data.key, id, line, name, text]);
        if (!call('end', 'number', ['number', 'number', 'number'], [1, Number(data.older), data.prepended ?? 0])) failed();
        break;
      case 'detail-state':
        call('detail_state', null, ['string', 'number'], [data.key, Number(data.current)]);
        break;
    }
  };
};
