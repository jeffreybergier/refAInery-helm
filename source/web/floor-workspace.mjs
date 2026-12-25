import { button, composer, confirmInline, content, date, el, group, label, live, panel, path, safeError, select } from './workspace-ui.mjs';
import { cancellable, reachable, timeline } from './workspace-model.mjs';
import { sessionKey } from './workspace-protocol.mjs';

const view = row => row?.job?.status || row?.managed?.run?.status || row?.managed?.status || '';
const current = api => api.floor().status === 'current';
const heading = row => row?.managed?.run?.objective || row?.managed?.title ||
  (row?.hasCustomTitle ? row.title : row?.promptPreview || row?.title) || '(Untitled session)';
const report = row => row?.managed?.report || row?.managed?.run?.report || row?.lastAnswer || row?.answerPreview || '';
const timestamp = row => Date.parse(row?.digest?.lastActivity ?? '') - Date.parse(row?.digest?.firstActivity ?? '');

function intake(api, root) {
  const agent = select('Root agent', []), priority = select('Priority', [['user-initiated', 'Normal'],
    ['user-interactive', 'Interactive'], ['background', 'Background']], api.draft('priority'));
  const bound = select('Time bound', [['unbound', 'Unbounded'], ['2h', '2 hours'], ['4h', '4 hours'], ['8h', '8 hours']], api.draft('bound'));
  priority.addEventListener('change', () => api.draft('priority', priority.value));
  bound.addEventListener('change', () => api.draft('bound', bound.value));
  const settings = el('details', '', el('summary', 'Intake settings'));
  const options = group();
  settings.append(group(label('Root agent', agent), label('Priority', priority), label('Time bound', bound)), options);
  let catalog, signature;
  const selected = new Map();
  function thinking() {
    options.replaceChildren(); selected.clear();
    for (const row of reachable(catalog ?? {}, agent.value)) {
      if (!row.thinkingLevels?.length) continue;
      const title = `Thinking: ${row.name || row.id}`;
      const field = select(title, row.thinkingLevels, api.draft(`think:${row.id}`) || row.thinkingLevel ||
        row.defaultThinkingLevel || (row.thinkingLevels.includes('medium') ? 'medium' : row.thinkingLevels.at(-1)));
      selected.set(row.id, field);
      field.addEventListener('change', () => api.draft(`think:${row.id}`, field.value));
      options.append(label(title, field));
    }
  }
  const form = composer(api, { name: 'Submit goal', context: 'floor-goal', action: 'goal', inputs: [settings],
    target: () => ({ root: agent.value, priority: priority.value, timeBound: bound.value,
      thinkingLevels: Object.fromEntries([...selected].map(([id, field]) => [id, field.value])) }),
    available: () => api.writable() && current(api) && !!catalog?.roots?.includes(agent.value) });
  const footer = el('footer', '', form);
  footer.className = 'workspace-dock';
  const refresh = () => form.querySelector('textarea').dispatchEvent(new Event('input'));
  agent.addEventListener('change', () => { api.draft('root', agent.value); thinking(); refresh(); });
  root.append(footer);
  let fetching = false;
  return async () => {
    footer.hidden = !api.writable();
    refresh();
    if (!api.writable() || !current(api) || catalog || fetching) return;
    fetching = true;
    try {
      catalog = await api.read('/api/roots');
      if (!root.isConnected) return;
      const roots = catalog.roots ?? [];
      signature = api.draft('root') || catalog.defaultRoot;
      agent.replaceChildren(...roots.map(id => new Option(id, id)));
      if (roots.includes(signature)) agent.value = signature;
      thinking(); refresh();
    } catch { /* Availability remains distinct from eligibility. */ }
    finally { fetching = false; }
  };
}

function detail(root, api, session, back) {
  const key = session.key, status = live(), outcome = live(), entries = el('ol'), actions = el('div');
  const variables = { tier: '2', order: 'asc', tip: '' };
  const tier = select('Transcript tier', [['1', 'Goal and report'], ['2', 'Conversation'], ['3', 'Activity'], ['4', 'Thinking']], variables.tier);
  const order = select('Transcript order', [['asc', 'Oldest first'], ['desc', 'Newest first']], variables.order);
  const branch = select('Saved branch', [['', 'Latest branch']], '');
  let rows = [], offset, revision, busy = 0, signature, selectedAction, active = true;
  const stats = el('details', '', el('summary', 'Session statistics'));
  const statsContent = el('div'); stats.append(statsContent);
  const pagination = button('More entries', () => load('older'));
  pagination.hidden = true;
  let statsRevision, statsRead = 0;
  async function readStats() {
    if (!stats.open || statsRead || !current(api)) return;
    statsRead = Date.now();
    try { statsContent.replaceChildren(el('pre', JSON.stringify(await api.read(`/api/pi-sessions/${key}/statistics`), null, 2))); }
    catch (error) { statsContent.textContent = safeError(error); }
    finally { statsRead = 0; }
  }
  stats.addEventListener('toggle', () => void readStats());
  function showEntry(row) {
    const node = el('li', '', el('h3', row.title || row.kind || 'Entry'));
    for (const part of row.body ?? []) if (typeof part.text === 'string') node.append(el('pre', part.text));
    return node;
  }
  async function load(mode = 'replace') {
    if (!current(api)) { status.textContent = 'Transcript not current. Waiting for FLOOR.'; return; }
    const id = ++busy;
    const params = { ...variables, format: 'text', errors: '0', ...(mode === 'older' && { offset }) };
    if (mode !== 'older') status.textContent = 'Reading transcript…';
    try {
      const item = await api.read(path(`/api/pi-sessions/${key}`, params));
      if (!active || id !== busy) return;
      if (mode === 'older' && item.cursor !== revision) { await load(); return; }
      status.textContent = item.job?.cancelRequested ? 'Cancelling' : view(item.summary) || item.job?.status ||
        (item.followup === 'running' ? 'Running' : item.followup === 'failed' ? 'Failed' : 'Idle');
      outcome.textContent = item.outcome ? [item.outcome.title, item.outcome.reason].filter(Boolean).join(': ') : '';
      const tips = [['', 'Latest branch'], ...(item.tips ?? []).map(tip => [String(tip.line), date(tip.timestamp) || `Line ${tip.line}`])];
      const idList = tips.map(tip => tip[0]).join(',');
      if (branch.dataset.list !== idList) { branch.replaceChildren(...tips.map(([line, name]) => new Option(name, line))); branch.dataset.list = idList; }
      branch.value = variables.tip; branch.disabled = tips.length <= 1;
      const managed = item.summary?.managed;
      const type = variables.tip ? '' : !managed && item.followup && item.followup !== 'running' ? 'followup' :
        !managed ? '' : managed.requestId && managed.agentId && item.job?.status === 'running' && !item.job.cancelRequested &&
        ['staged', 'ready', 'running', 'waiting'].includes(managed.status) ? 'steer' : item.canReply ? 'reply' : '';
      const descriptor = `${type}:${api.writable()}`;
      if (selectedAction !== descriptor) {
        selectedAction = descriptor;
        actions.replaceChildren();
        if (type && api.writable()) actions.append(composer(api, { name: type === 'steer' ? 'Steer agent' : type === 'reply' ? 'Reply' : 'Follow up',
          context: `${type}:${key}`, action: type, target: () => ({ key, id: managed?.requestId, agent: managed?.agentId }),
          available: () => active && current(api) && api.writable() }));
      }
      revision = item.cursor;
      if (mode === 'older') { rows.push(...item.entries); entries.append(...item.entries.map(showEntry)); }
      else if (JSON.stringify(rows.slice(0, item.entries.length)) !== JSON.stringify(item.entries)) {
        rows = [...item.entries]; entries.replaceChildren(...rows.map(showEntry));
      }
      offset = item.nextOffset;
      pagination.hidden = offset == null;
      if (statsRevision !== item.statisticsRevision) {
        statsRevision = item.statisticsRevision;
        // Do not re-probe statistics with every transcript patch. It remains
        // separately refreshable while the disclosure is open.
        if (stats.open && !statsContent.childNodes.length) void readStats();
      }
    } catch (err) { if (id === busy) status.textContent = safeError(err); }
  }
  for (const [field, name] of [[tier, 'tier'], [order, 'order'], [branch, 'tip']]) field.addEventListener('change', () => {
    variables[name] = field.value; rows = []; entries.replaceChildren(); void load();
  });
  const dock = el('footer', '', status, outcome, actions,
    group(label('Tier', tier), label('Order', order), label('Branch', branch)));
  dock.className = 'workspace-dock';
  const title = el('h2', session.title);
  root.replaceChildren(button('Back to Sessions', back), title, stats, button('Refresh statistics', () => { stats.open = true; return readStats(); }),
    entries, pagination, dock);
  title.tabIndex = -1; title.focus();
  function update() {
    const next = api.floor().value.sessions.find(row => row.key === key);
    if (next) title.textContent = next.title;
    const nextSignature = `${api.floor().status}:${JSON.stringify(next)}`;
    if (signature !== nextSignature) { signature = nextSignature; void load(); }
  }
  update();
  return { update, close() { active = false; } };
}

export function floorWorkspace(root, api) {
  const scope = select('Session scope', [['managed', 'Managed'], ['pi', 'Ordinary Pi'], ['all', 'All']], api.draft('floor-scope'));
  const sort = select('Session sort', [['submitted', 'Submitted (newest)'], ['updated', 'Updated (newest)'], ['updated-asc', 'Updated (oldest)']]);
  const search = el('input'); search.type = 'search'; search.value = api.draft('floor-search') ?? '';
  const unread = el('input'); unread.type = 'checkbox'; unread.checked = api.draft('floor-unread') === 'yes';
  const list = el('div'), status = live(), more = button('Show more sessions', () => { limit += 40; paint(); });
  const screen = el('div'), listView = panel('Sessions', group(label('Scope', scope), label('Sort', sort), label('Search', search), label('Unread only', unread)), status,
    button('Mark all read', async () => {
      if (api.writable() && current(api)) await mark('/api/pi-sessions/read');
    }), list, more);
  const receiptButton = listView.querySelector('button');
  root.append(listView, screen);
  const refreshIntake = intake(api, listView);
  let limit = 40, detailView, selection, lastQueue, requestRows = [];
  const cards = new Map();
  const pending = new Set();
  async function mark(url) {
    try { await api.read(url, { intent: 'read' }); }
    catch (error) { status.textContent = safeError(error); }
  }
  function go(row) {
    if (!sessionKey.test(row.key)) return;
    detailView?.close();
    selection = row.key; listView.hidden = true; screen.hidden = false;
    detailView = detail(screen, api, row, () => {
      detailView.close(); detailView = null; listView.hidden = false; screen.hidden = true;
      cards.get(selection)?.open?.focus();
    });
  }
  function createCard(unit) {
    const article = el('article'), title = el('h3'), line = el('p'), preview = el('p'), dates = el('p'), childList = el('div');
    const disclosure = el('details', '', el('summary'), childList);
    const open = button('Open transcript', () => card.unit.session && go(card.unit.session));
    const operations = group(open), feedback = live();
    const read = button('Mark read', () => card.unit.session && mark(`/api/pi-sessions/${card.unit.session.key}/read`));
    operations.append(read);
    for (const [kind, caption] of [['wrap-up', 'Wrap up'], ['cancel', 'Cancel']]) {
      const action = button(caption, async () => {
        const target = card.unit.request;
        if (!target || pending.has(card.unit.key) || !api.writable() || !current(api) ||
            !(kind === 'wrap-up' ? target.canWrapUp && !target.cancelRequested : cancellable(target))) return;
        const id = card.unit.key;
        pending.add(id);
        if (!await confirmInline(article, `${caption} this managed run?`) || !article.isConnected || !current(api) || !api.writable() ||
            !(kind === 'wrap-up' ? card.unit.request?.canWrapUp && !card.unit.request.cancelRequested : cancellable(card.unit.request))) {
          pending.delete(id); return;
        }
        try { feedback.textContent = api.outcome(await api.send(kind, { id }), kind); }
        catch (error) { feedback.textContent = safeError(error); }
        finally { pending.delete(id); }
      });
      action.dataset.kind = kind;
      operations.append(action);
    }
    article.append(title, line, preview, dates, operations, feedback, disclosure);
    const card = { unit, article, title, line, preview, dates, operations, read, disclosure, childList, open, children: new Map() };
    return card;
  }
  function cardUpdate(card, unit) {
    card.unit = unit;
    const { session, request, children } = unit;
    const runtime = timestamp(session);
    card.title.textContent = heading(session ?? request);
    card.line.textContent = [request?.cancelRequested ? 'Cancelling' : request?.status || view(session),
      Number.isFinite(runtime) && runtime >= 0 ? `Runtime: ${Math.round(runtime / 1000)} s` : '', session?.managed?.kind || request?.rootAgent || request?.root,
      session?.unread ? 'Unread' : ''].filter(Boolean).join(' · ');
    card.preview.textContent = content(report(session));
    card.dates.textContent = [date(request?.receivedAt ?? session?.job?.receivedAt), date(session?.modified)].filter(Boolean).join(' · ');
    card.open.hidden = !session;
    card.read.hidden = !session?.unread || !api.writable() || !current(api);
    card.operations.querySelector('[data-kind="wrap-up"]').hidden = !api.writable() || !request?.canWrapUp || request.cancelRequested || !current(api);
    card.operations.querySelector('[data-kind="cancel"]').hidden = !api.writable() || !cancellable(request) || !current(api);
    card.disclosure.hidden = !children.length;
    card.disclosure.firstElementChild.textContent = `${children.length} spawned ${children.length === 1 ? 'session' : 'sessions'}`;
    const wanted = new Set(children.map(child => child.key));
    for (const [key, node] of card.children) if (!wanted.has(key)) { node.remove(); card.children.delete(key); }
    for (const child of children) {
      let node = card.children.get(child.key);
      if (!node) {
        node = el('article', '', el('h4'), el('p'), el('p'), button('Open child transcript', () => go(child)));
        card.childList.append(node); card.children.set(child.key, node);
      }
      node.children[0].textContent = heading(child);
      node.children[1].textContent = [view(child), child.managed?.kind, child.unread ? 'Unread' : ''].filter(Boolean).join(' · ');
      node.children[2].textContent = content(report(child));
    }
  }
  function paint() {
    const live = api.floor();
    receiptButton.hidden = !api.writable() || live.status !== 'current';
    const ids = new Map(requestRows.map(row => [row.id ?? row.requestId, row]));
    const values = { ...live.value, requests: live.value.requests.map(row => {
      const detail = ids.get(row.id ?? row.requestId);
      return detail?.status === row.status ? { ...detail, ...row } : row;
    }) };
    const all = timeline(values, { scope: scope.value, sort: sort.value, search: search.value, unread: unread.checked });
    const visible = all.slice(0, limit);
    const keep = new Set(visible.map(x => x.key));
    for (const [id, card] of cards) if (!keep.has(id)) { card.article.remove(); cards.delete(id); }
    for (const [index, row] of visible.entries()) {
      if (!cards.has(row.key)) cards.set(row.key, createCard(row));
      const card = cards.get(row.key);
      cardUpdate(card, row);
      if (list.children[index] !== card.article) list.insertBefore(card.article, list.children[index] ?? null);
    }
    status.textContent = live.status !== 'current' ? 'FLOOR not current.' : `${all.length} ${all.length === 1 ? 'session or run' : 'sessions or runs'}.`;
    more.hidden = limit >= all.length;
  }
  function sortDefault() { sort.value = api.draft(`floor-sort:${scope.value}`) || (scope.value === 'managed' ? 'submitted' : 'updated'); }
  sortDefault();
  scope.addEventListener('change', () => { api.draft('floor-scope', scope.value); sortDefault(); paint(); });
  sort.addEventListener('change', () => { api.draft(`floor-sort:${scope.value}`, sort.value); paint(); });
  search.addEventListener('input', () => { api.draft('floor-search', search.value); paint(); });
  unread.addEventListener('change', () => { api.draft('floor-unread', unread.checked ? 'yes' : 'no'); paint(); });
  function update() {
    paint(); detailView?.update(); void refreshIntake();
    const value = api.floor(), signature = value.status === 'current' ? JSON.stringify(value.value.requests) : '';
    if (signature === lastQueue) return;
    lastQueue = signature;
    if (!signature) { requestRows = []; return; }
    if (!value.value.requests.length) { requestRows = []; return; }
    void api.read('/api/requests').then(rows => {
      if (list.isConnected && lastQueue === signature && Array.isArray(rows)) { requestRows = rows; paint(); }
    }).catch(() => { if (lastQueue === signature) { lastQueue = undefined; requestRows = []; paint(); } });
  }
  update();
  return { update, close() { detailView?.close(); } };
}
