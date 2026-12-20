import { button, confirmInline, el, group, live, panel, path, safeError } from './workspace-ui.mjs';
import { floorWorkspace } from './floor-workspace.mjs';
import { messWorkspace } from './mess-workspace.mjs';
import { mailWorkspace } from './mail-workspace.mjs';

function configWorkspace(root, api) {
  const status = live(), items = el('div');
  let revision = 0;
  async function load(refresh = false) {
    const own = ++revision;
    status.textContent = 'Reading configuration…';
    try {
      const value = await api.read(path('/api/config', { refresh: refresh ? '1' : undefined }));
      if (!items.isConnected || own !== revision) return;
      items.replaceChildren(group(...['Agents', 'Tools', 'Skills'].map(name => {
        const link = el('a', name); link.href = `#helm-${name.toLowerCase()}`; return link;
      })));
      for (const [name, rows] of [['Agents', value.agents], ['Tools', value.tools], ['Skills', value.skills]]) {
        const section = panel(name);
        section.id = `helm-${name.toLowerCase()}`;
        if (name === 'Tools') section.append(group(el('span', value.pi?.catalog?.probedAt ?
          `Probed ${new Date(value.pi.catalog.probedAt).toLocaleString()}` : 'Tool catalog has not been probed'),
        button('Re-probe catalog', () => load(true))));
        for (const row of rows ?? []) {
          const details = el('details', '', el('summary', row.name || row.id || 'Unnamed'), el('p', row.description || ''),
            el('pre', JSON.stringify(row, null, 2)));
          section.append(details);
        }
        if (!rows?.length) section.append(el('p', 'No entries available.'));
        items.append(section);
      }
      status.textContent = 'Active configuration (read-only).';
    } catch (error) { if (own === revision) status.textContent = safeError(error); }
  }
  root.append(panel('Configuration', status, items));
  void load();
  return {};
}

export function makeWorkspace(root, rpc) {
  let scope, current = { sessions: [], requests: [] }, status = 'connecting', writable = false;
  let mode = /^#helm-(agents|tools|skills)$/.test(location.hash) ? 'Config' : 'Sessions', active;
  const drafts = new Map();
  const nav = el('nav'), frame = el('div'), pendingBox = el('aside'), controls = live();
  nav.setAttribute('aria-label', 'Modules');
  const pages = { Sessions: floorWorkspace, Messages: messWorkspace, Mail: mailWorkspace, Config: configWorkspace };
  const tabs = new Map(Object.keys(pages).map(name => [name, button(name, () => open(name))]));
  nav.append(...tabs.values());
  root.append(nav, controls, pendingBox, frame);

  async function read(path, { intent, body } = {}) {
    const answer = await rpc({ mode: 'resource', path, intent, body });
    if (answer.status < 200 || answer.status >= 300) {
      throw Object.assign(new Error(answer.body?.error || `NOC returned ${answer.status}.`), { status: answer.status });
    }
    return answer.body;
  }
  const api = {
    read,
    writable: () => writable,
    floor: () => ({ value: current, status }),
    draft: (context, text) => {
      if (!scope) return;
      const key = `helm-draft:${scope}:${context}`;
      if (text !== undefined) {
        if (text) drafts.set(key, text); else drafts.delete(key);
        try { if (text) sessionStorage.setItem(key, text); else sessionStorage.removeItem(key); } catch {}
        return;
      }
      try { return drafts.get(key) ?? sessionStorage.getItem(key); } catch { return drafts.get(key); }
    },
    send: async (action, input) => {
      const result = await rpc({ mode: 'send', action, input });
      void showPending();
      return result;
    },
    outcome(result, action) {
      if (result.state === 'unknown') return 'Outcome unknown. See Saved operations before trying again.';
      if (result.state !== 'accepted') return result.body?.error || 'NOC did not accept the operation.';
      if (action === 'mailQueue') return 'Queued by MESS; delivery not confirmed.';
      if (action === 'chat') return 'Accepted by Matrix; delivery not confirmed.';
      return 'Accepted by FLOOR.';
    },
  };
  async function showPending() {
    if (!scope) return;
    try {
      const { rows } = await rpc({ mode: 'pending' });
      if (!scope || !rows.length) { pendingBox.replaceChildren(); return; }
      const details = el('details', '', el('summary', `Saved operations (${rows.length})`));
      details.open = true;
      for (const { operation: op } of rows) {
        const notice = live();
        const action = op.retry ? button('Resolve or retry exact operation', async () => {
          try {
            const result = await rpc({ mode: 'retry', slot: op.slot });
            controls.textContent = api.outcome(result, op.intent === 'mess-send' ? 'chat' : '');
            await showPending();
          } catch (err) { notice.textContent = safeError(err); }
        }) : button('I checked; dismiss this hold', async () => {
          if (!await confirmInline(details, 'Only dismiss after checking the transcript, outbox, or Sent. This does not send anything.')) return;
          try { await rpc({ mode: 'dismiss', slot: op.slot }); await showPending(); }
          catch (err) { notice.textContent = safeError(err); }
        });
        action.disabled = !writable;
        details.append(panel(op.slot, el('p', op.retry ? 'Unconfirmed; retries reuse the exact saved operation.' :
          'Unconfirmed; this action cannot be retried safely. Check the destination first.'),
        el('pre', op.body.goal ?? op.body.message ?? op.body.text ?? op.body.prompt ?? ''), action, notice));
      }
      pendingBox.replaceChildren(details);
    } catch { /* A lost session hides this surface through revoke(). */ }
  }
  function open(name) {
    for (const [key, tab] of tabs) tab.setAttribute('aria-pressed', String(key === name));
    active?.close?.();
    mode = name;
    const view = el('div');
    frame.replaceChildren(view);
    active = pages[mode](view, api);
  }
  return {
    show() { if (!active) open(mode); void showPending(); },
    update(message) {
      if (message.type === 'scope') { scope = message.scope; void showPending(); }
      if (message.type === 'workspace-policy' && writable !== message.writable) {
        writable = message.writable;
        if (active) open(mode);
      }
      if (message.type === 'state') {
        status = message.status;
        controls.textContent = `FLOOR: ${status === 'cached' ? 'cached or reconnecting' : status}. ${writable ? 'Writes enabled.' : 'Read-only.'}`;
      }
      if (message.type === 'workspace-floor') current = { sessions: message.sessions, requests: message.requests };
      if (['workspace-floor', 'state'].includes(message.type)) active?.update?.();
      if (message.type === 'revoked') {
        scope = null; writable = false; drafts.clear();
        active?.close?.(); active = null; frame.replaceChildren(); pendingBox.replaceChildren();
      }
    },
  };
}
