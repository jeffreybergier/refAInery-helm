import { makeWorkspace } from './workspace.mjs';

const root = document.querySelector('#workspace');
const status = document.querySelector('#status');
const worker = new Worker('./workspace-worker.mjs', { type: 'module' });
const pending = new Map();
let serial = 0;

function rpc(data) {
  return new Promise((resolve, reject) => {
    const id = ++serial;
    const timer = setTimeout(() => {
      pending.delete(id);
      reject(new Error('NOC response is unconfirmed.'));
    }, 65000);
    pending.set(id, { resolve, reject, timer });
    worker.postMessage({ ...data, id, type: 'workspace' });
  });
}

const workspace = makeWorkspace(root, rpc);
function stop(message) {
  worker.terminate();
  root.hidden = true;
  workspace.update({ type: 'revoked' });
  for (const request of pending.values()) {
    clearTimeout(request.timer);
    request.reject(new Error(message));
  }
  pending.clear();
  status.textContent = message;
}
worker.onerror = () => stop('Workspace unavailable. Reload to reconnect.');
worker.onmessage = ({ data }) => {
  if (data.type === 'revoked') return stop('Your NOC session is no longer authorized. Reload to sign in.');
  if (data.type === 'workspace-answer') {
    const request = pending.get(data.id);
    if (!request) return;
    clearTimeout(request.timer);
    pending.delete(data.id);
    if (data.error) request.reject(new Error(data.error));
    else request.resolve(data.body);
    return;
  }
  workspace.update(data);
  if (data.type === 'scope') {
    status.textContent = '';
    root.hidden = false;
    workspace.show();
  } else if (data.type === 'state' && root.hidden) {
    status.textContent = 'Workspace unavailable. Check NOC and browser storage.';
  }
};
