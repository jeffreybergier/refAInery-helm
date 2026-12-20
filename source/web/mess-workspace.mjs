import { button, composer, date, el, group, live, panel, path, safeError } from './workspace-ui.mjs';

const route = '/api/mess/';
function download(label, url) {
  const link = el('a', label); link.href = url; link.download = ''; return link;
}
function description(message) { return [message.edited ? 'edited' : '', message.redacted ? 'redacted' : ''].filter(Boolean).join(', '); }

function messageCard(api, room, message, nested = false) {
  const status = live(), item = el('article', '', el('h3', `${message.sender || 'Unknown sender'}${date(message.timestamp) ? ` · ${date(message.timestamp)}` : ''}`),
    el('p', description(message)), el('pre', message.redacted ? '[Message redacted]' : message.text || '[No text]'));
  function showMedia(part, media) {
    if (message.redacted) return;
    const url = path(`${route}media`, { id: room, event: message.id, part });
    if (!media.available) { item.append(el('p', `${media.name || media.kind || 'Media'} is unavailable.`)); return; }
    const links = group(download(`Download ${media.name || media.kind || 'media'}`, `${url}&download=1`));
    const tag = ['image', 'sticker'].includes(media.kind) || part != null ? 'img' :
      media.kind === 'video' ? 'video' : media.kind === 'audio' ? 'audio' : '';
    if (tag) links.prepend(button(`Preview ${media.name || media.kind || 'emoji'}`, trigger => {
      const node = el(tag); node.src = url;
      if (tag === 'img') node.alt = media.name || 'Matrix media'; else node.controls = true;
      node.addEventListener('error', () => { status.textContent = 'Could not load media.'; node.remove(); });
      links.append(node); trigger.hidden = true;
    }));
    item.append(links);
  }
  if (message.media) showMedia(undefined, message.media);
  for (const [index, part] of (message.parts ?? []).entries()) if (part.emoji) showMedia(index, { available: part.available, name: part.emoji });
  if (nested || message.redacted) return item;
  if (message.replyTo) item.append(button('Show reply target', async trigger => {
    try {
      const result = await api.read(path(`${route}event`, { id: room, event: message.replyTo }));
      item.append(messageCard(api, room, result.message ?? result, true)); trigger.hidden = true;
    } catch (error) { status.textContent = safeError(error); }
  }));
  for (const [kind, title] of [['reactions', 'Reactions'], ['thread', 'Thread']]) {
    const event = kind === 'thread' ? message.threadRoot || message.id : message.id;
    const disclosure = el('details', '', el('summary', title)), rows = el('div');
    let after, loaded = false, seen = new Set();
    const next = button('More', load); next.hidden = true;
    async function load() {
      try {
        const data = await api.read(path(`${route}relations`, { id: room, event, kind, from: after }));
        for (const value of data.items ?? []) {
          if (seen.has(value.id)) continue;
          seen.add(value.id);
          rows.append(kind === 'thread' ? messageCard(api, room, value, true) : el('p', `${value.key || value.reaction || ''} ${value.sender || ''}`));
        }
        next.hidden = !data.next || data.next === after;
        after = data.next;
        if (!seen.size) rows.textContent = 'No entries.';
        status.textContent = next.hidden ? '' : 'More entries available; results are partial.';
      } catch (error) { status.textContent = safeError(error); }
    }
    disclosure.append(rows, next);
    disclosure.addEventListener('toggle', () => { if (disclosure.open && !loaded) { loaded = true; void load(); } });
    item.append(disclosure);
  }
  item.append(status);
  return item;
}

export function messWorkspace(root, api) {
  const list = el('div'), detail = el('div'), status = live();
  const rooms = new Map();
  let selected, older, conversationPage, generation = 0, refreshTimer, loading = false, dirty = false, closed = false, detailUpdate;
  const back = button('Back to conversations', () => {
    ++generation; detailUpdate = null; selected = null; detail.replaceChildren(); list.hidden = false;
    moreRooms.hidden = !conversationPage;
    list.querySelector('button')?.focus();
  });
  const moreRooms = button('More conversations', () => loadRooms(true));
  moreRooms.hidden = true;
  async function loadRooms(append = false) {
    try {
      const body = await api.read(path(`${route}conversations`, { after: append ? conversationPage : null }));
      if (closed) return;
      if (!append) rooms.clear();
      for (const room of body.conversations ?? []) rooms.set(room.id, room);
      conversationPage = body.next;
      moreRooms.hidden = !body.next || !!selected;
      list.replaceChildren(...[...rooms.values()].map(room => button(`${room.title || room.id}${room.sendText ? '' : ' · Read-only'}`, () => open(room))));
      status.textContent = rooms.size ? 'Conversations loaded.' : 'No available conversations.';
    } catch (error) { status.textContent = safeError(error); }
  }
  function open(room) {
    const own = ++generation;
    selected = room; older = null; list.hidden = true; moreRooms.hidden = true;
    const messages = new Map(), nodes = new Map();
    const transcript = el('div'), composerPanel = el('div');
    const title = el('h2', room.title || room.id); title.tabIndex = -1;
    const more = button('Load older messages', () => history(true)); more.hidden = true;
    const dock = el('footer', '', composerPanel); dock.className = 'workspace-dock';
    detail.replaceChildren(back, title, more, transcript, dock);
    title.focus();
    let permission;
    function updateComposer() {
      const allowed = api.writable() && (rooms.get(room.id)?.sendText ?? room.sendText);
      if (permission === allowed) return;
      permission = allowed;
      composerPanel.replaceChildren(allowed ? composer(api, { name: 'Send message', context: `chat:${room.id}`, action: 'chat',
        target: () => ({ id: room.id, provider: room.provider, account: room.account }), available: () => permission && api.writable() }) :
        el('p', 'This conversation is read-only in HELM.'));
    }
    function render() {
      const ordered = [...messages.values()].sort((a, b) => (a.timestamp ?? 0) - (b.timestamp ?? 0) || a.id.localeCompare(b.id));
      const anchored = document.activeElement;
      for (const [index, row] of ordered.entries()) {
        if (!nodes.has(row.id)) nodes.set(row.id, messageCard(api, room.id, row));
        const node = nodes.get(row.id);
        if (transcript.children[index] !== node) transcript.insertBefore(node, transcript.children[index] ?? null);
      }
      if (anchored && anchored !== document.activeElement && transcript.contains(anchored)) anchored.focus({ preventScroll: true });
    }
    async function history(append = false) {
      if (loading) { dirty = true; return; }
      loading = true;
      try {
        let cursor = append ? older : null;
        for (let i = 0; i < (append ? 1 : 8); i++) {
          const data = await api.read(path(`${route}history`, { id: room.id, from: cursor }));
          if (generation !== own || closed) return;
          let overlaps = false;
          for (const row of data.messages ?? []) {
            if (typeof row.id !== 'string') continue;
            const prior = messages.get(row.id);
            if (prior) overlaps = true;
            if (!prior || JSON.stringify(prior) !== JSON.stringify(row)) {
              messages.set(row.id, row);
              nodes.get(row.id)?.remove(); nodes.delete(row.id);
            }
          }
          if (append || messages.size === data.messages?.length) older = data.next;
          if (append || overlaps || !data.next || cursor === data.next || i === 0 && older === data.next) break;
          cursor = data.next;
        }
        more.hidden = !older;
        render(); status.textContent = messages.size ? 'Conversation history loaded.' : 'No available conversation history.';
      } catch (error) { if (own === generation) status.textContent = safeError(error); }
      finally {
        loading = false;
        if (dirty) { dirty = false; detailUpdate?.(); }
      }
    }
    detailUpdate = () => { updateComposer(); void history(); };
    detailUpdate();
  }
  root.append(panel('Messages', status, button('Refresh conversations', () => loadRooms()), list, moreRooms, detail));
  const stream = new EventSource(`${route}events`);
  stream.addEventListener('changed', () => {
    if (refreshTimer) return;
    refreshTimer = setTimeout(async () => { refreshTimer = undefined; await loadRooms(); detailUpdate?.(); }, 250);
  });
  stream.addEventListener('error', () => { if (!closed) status.textContent = 'Conversation updates unavailable; reconnecting.'; });
  void loadRooms();
  return { close() { closed = true; ++generation; stream.close(); clearTimeout(refreshTimer); } };
}
