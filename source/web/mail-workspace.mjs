import { button, content, date, el, group, label, live, panel, path, safeError, select } from './workspace-ui.mjs';

const mail = '/api/mess/mail';
const passive = new Set('abbr b blockquote br code dd del div dl dt em h1 h2 h3 h4 h5 h6 hr i li ol p pre s small span strong sub sup table tbody td th thead tfoot tr u ul'.split(' '));
const discard = new Set('script style template noscript iframe object embed form head textarea base link meta'.split(' '));

// Parse only in a template's inert document, then rebuild a URL- and
// attribute-free passive tree. No untrusted element itself enters the page.
export function passiveMail(html) {
  if (typeof html !== 'string' || html.length > 2 * 1024 * 1024) throw new Error('HTML content is too large.');
  const source = el('template'); source.innerHTML = html;
  let count = 0;
  const visible = el('div');
  function copy(from, to, depth) {
    for (const node of from.childNodes) {
      if (++count > 50_000 || depth > 96) throw new Error('HTML is too complex to display.');
      if (node.nodeType === 3) to.append(node.textContent);
      else if (node.nodeType === 1 && node.namespaceURI === 'http://www.w3.org/1999/xhtml' && !discard.has(node.localName)) {
        if (passive.has(node.localName)) {
          const clean = el(node.localName); copy(node, clean, depth + 1); to.append(clean);
        } else if (node.localName === 'img' && node.getAttribute('alt')) to.append(`[Image: ${node.getAttribute('alt')}]`);
        else copy(node, to, depth + 1);
      }
    }
  }
  copy(source.content, visible, 0);
  return visible;
}

const post = (api, action, body) => api.read(mail, { intent: 'mess-mail', body: { ...body, action } });
const apiPath = (action, data) => path(`${mail}/${action}`, data);
const headline = message => [message.seen === false && 'Unread', message.flagged && 'Flagged', message.subject || '(No subject)', content(message.from)].filter(Boolean).join(' · ');
const copyFile = file => new Promise((resolve, reject) => {
  const reader = new FileReader();
  reader.onload = () => resolve({ name: file.name, data: reader.result.split(',', 2)[1] });
  reader.onerror = () => reject(new Error('Could not read the attachment.'));
  reader.readAsDataURL(file);
});

async function draft(root, api, context) {
  const status = live(), display = panel('Compose email', status);
  root.replaceChildren(display);
  const contextKey = `mail:${JSON.stringify(context)}`;
  const fields = Object.fromEntries(['to', 'cc', 'bcc', 'subject', 'body'].map(name => [name, el(name === 'body' ? 'textarea' : 'input')]));
  const file = el('input'); file.type = 'file'; file.multiple = true;
  fields.body.rows = 8;
  const lastReview = el('div');
  const controls = group(button('Cancel composition', () => root.replaceChildren()));
  try {
    const result = await post(api, 'draft', context);
    if (!display.isConnected) return;
    for (const [name, field] of Object.entries(fields)) {
      field.name = `mail-${name}`;
      field.value = api.draft(`${contextKey}:${name}`) ?? content(result[name]);
      field.addEventListener('input', () => api.draft(`${contextKey}:${name}`, field.value));
    }
    const fixedFrom = el('p', `From: ${content(result.from) || 'Configured sender'}`);
    const review = button('Review email', async () => {
      try {
        const input = { ...context, ...Object.fromEntries(Object.entries(fields).map(([name, field]) => [name, field.value])) };
        if (file.files.length > 3 || [...file.files].some(part => part.size > 2 * 1024 * 1024)) throw new Error('Choose at most three attachments, each at most 2 MiB.');
        if (file.files.length) input.attachments = await Promise.all([...file.files].map(copyFile));
        const { token, preview } = await post(api, 'review', input);
        if (!display.isConnected || typeof token !== 'string' || !preview) return;
        form.hidden = true;
        const confirmButton = button('Confirm and queue email', async () => {
          if (!api.writable() || !confirmButton.isConnected) return;
          try {
            const outcome = await api.send('mailQueue', { account: context.account, token });
            status.textContent = api.outcome(outcome, 'mailQueue');
            if (outcome.state === 'accepted') for (const name of Object.keys(fields)) api.draft(`${contextKey}:${name}`, '');
          } catch (err) { status.textContent = safeError(err); }
          finally { lastReview.replaceChildren(); }
        });
        const edit = button('Edit draft', () => { lastReview.replaceChildren(); form.hidden = false; fields.body.focus(); });
        const lines = ['from', 'to', 'cc', 'bcc', 'subject', 'body'].map(name => `${name}: ${content(preview[name])}`);
        for (const part of preview.attachments ?? []) lines.push(`Attachment: ${part.name} (${part.size ?? '?'} bytes)`);
        lastReview.replaceChildren(el('h3', 'Review exactly what will be queued'), el('pre', lines.join('\n')), group(edit, confirmButton));
        confirmButton.focus();
        status.textContent = '';
      } catch (error) { status.textContent = safeError(error); }
    });
    const form = el('div', '', fixedFrom, ...Object.entries(fields).map(([name, input]) => label(name, input)), label('Attachments', file), review);
    display.append(form, lastReview, controls);
    fields.to.focus();
  } catch (error) { status.textContent = safeError(error); display.append(controls); }
}

export function mailWorkspace(root, api) {
  const account = select('Account', []), box = select('Mailbox', []), field = select('Search field', [['from', 'Sender'], ['subject', 'Subject'], ['body', 'Body']]);
  const search = el('input'); search.type = 'search';
  const status = live(), coverage = live(), rows = el('div'), reader = el('div'), compose = el('div');
  let accounts = [], folders = [], page, activeSearch, generation = 0, opening = 0, closed = false, outbox;
  const capability = () => accounts.find(row => row.name === account.value);
  const writable = () => api.writable() && capability()?.local === true;
  const scope = () => ({ account: account.value, mailbox: box.value });
  const refreshOutbox = button('Read outbox', async () => {
    const selected = account.value;
    try {
      const value = await api.read(apiPath('outbox', { account: selected }));
      if (selected !== account.value || closed) return;
      outbox.replaceChildren(...(value.rows ?? value.entries ?? []).map(row => el('p', [row.subject, row.kind, row.status, row.error].filter(Boolean).join(' · '))));
      if (!outbox.childNodes.length) outbox.textContent = 'No waiting or unconfirmed items.';
    } catch (err) { status.textContent = safeError(err); }
  });
  outbox = el('div');
  const sendNew = button('Compose email', () => draft(compose, api, { account: account.value }));
  const more = button('More email', () => load(true));
  const refresh = button('Refresh mailbox', () => { search.value = ''; activeSearch = undefined; return load(); });
  const lookup = button('Search mailbox', () => { activeSearch = search.value.trim() ? { field: field.value, query: search.value } : undefined; return load(); });
  const browser = panel('Mail', group(label('Account', account), label('Mailbox', box)), group(label('Search', search), label('In', field), lookup, refresh),
    group(sendNew, refreshOutbox), status, coverage, outbox, rows, more, reader, compose);
  root.append(browser);
  function controls() {
    sendNew.disabled = !writable();
    refreshOutbox.hidden = !capability()?.local;
  }
  async function load(append = false) {
    const own = ++generation;
    if (!append) { page = undefined; rows.replaceChildren(); }
    more.hidden = true;
    if (!box.value) return;
    const target = scope();
    try {
      const data = await api.read(apiPath(activeSearch ? 'search' : 'list', { ...target, ...activeSearch, page }));
      if (closed || generation !== own) return;
      for (const item of data.messages ?? []) rows.append(button(headline(item), () => read({ ...target, id: item.id })));
      const info = data.coverage ?? folders.find(row => row.id === target.mailbox)?.coverage;
      coverage.textContent = info?.complete ? 'Complete history coverage reported.' : 'History coverage is partial or unknown.';
      const prior = page;
      page = data.next ?? data.nextPage;
      more.hidden = !page || page === prior;
      status.textContent = rows.childNodes.length ? 'Mailbox loaded.' : 'No email in available history.';
    } catch (err) { if (generation === own) status.textContent = safeError(err); }
  }
  async function mailboxes() {
    const chosen = account.value;
    ++generation; ++opening; rows.replaceChildren(); reader.replaceChildren(); outbox.replaceChildren();
    controls(); more.hidden = true; search.value = ''; activeSearch = undefined;
    try {
      folders = (await api.read(apiPath('mailboxes', { account: chosen }))).mailboxes ?? [];
      if (account.value !== chosen || closed) return;
      box.replaceChildren(...folders.map(row => new Option(row.name, row.id)));
      const inbox = folders.find(row => row.role === 'inbox');
      if (inbox) box.value = inbox.id;
      await load();
    } catch (err) { status.textContent = safeError(err); }
  }
  async function read(target) {
    const own = ++opening;
    status.textContent = 'Reading email…';
    try {
      const item = await api.read(apiPath('read', target));
      if (closed || own !== opening) return;
      const preview = panel(item.subject || '(No subject)', el('p', `From: ${content(item.from)} · To: ${content(item.to)} · ${date(item.date)}`));
      const view = select('Mail view', [['auto', 'Auto'], ['plain', 'Plain text'], ['html', 'HTML (inert)']], api.draft('mail-format'));
      const body = el('div'), contentStatus = live();
      let version = 0, next = item.nextOffset;
      const readable = el('pre', item.text ?? '(No plain-text part)');
      const moreText = button('Read more text', async () => {
        try {
          const value = await api.read(apiPath('content', { ...target, format: 'text', offset: next }));
          if (!preview.isConnected || view.value === 'html') return;
          readable.textContent += value.text ?? '';
          const prior = next; next = value.nextOffset; moreText.hidden = next == null || prior === next;
        } catch (err) { contentStatus.textContent = safeError(err); }
      });
      async function paint() {
        const own = ++version;
        const html = view.value === 'html' || (view.value === 'auto' && item.htmlOnly);
        body.replaceChildren();
        moreText.hidden = html || next == null;
        if (!html) { body.append(readable); return; }
        if (!item.hasHtml && !item.htmlOnly) { body.append(el('p', 'No HTML part.')); return; }
        try {
          const value = await api.read(apiPath('content', { ...target, format: 'html' }));
          if (preview.isConnected && own === version) body.replaceChildren(passiveMail(value.html));
        } catch (err) { if (own === version) contentStatus.textContent = safeError(err); }
      }
      view.addEventListener('change', () => { api.draft('mail-format', view.value); void paint(); });
      preview.append(label('View', view), body, contentStatus, moreText);
      for (const part of item.attachments ?? []) {
        if (part.tooLarge) preview.append(el('p', `${part.name}: too large to download`));
        else { const link = el('a', `Download ${part.name}`); link.href = apiPath('attachment', { ...target, part: part.id }); link.download = ''; preview.append(link); }
      }
      const threads = el('div');
      if (capability()?.local) preview.append(button('Show thread', async () => {
        try {
          const value = await api.read(apiPath('thread', { account: target.account, id: target.id }));
          threads.replaceChildren(...(value.messages ?? []).map(row => button(headline(row), () => read({ account: target.account, mailbox: row.mailbox, id: row.id }))));
        } catch (err) { contentStatus.textContent = safeError(err); }
      }), threads);
      if (writable()) {
        const triage = group();
        const change = async (action, data) => {
          try {
            const value = await post(api, action, { ...target, ...data });
            contentStatus.textContent = value.status === 'queued' ? 'Change queued for sync.' : 'Change accepted.';
            if (action === 'move') await load();
            else item[data.flag] = data.value;
          } catch (err) { contentStatus.textContent = `${safeError(err)} Refresh before trying again.`; }
        };
        const original = { mailbox: target.mailbox, id: target.id };
        const destination = select('Destination', folders.filter(row => row.id !== target.mailbox).map(row => [row.id, row.name]));
        triage.append(...[['Reply', { reply: original }], ['Reply all', { reply: original, all: true }], ['Forward', { forward: original }]].map(([caption, source]) =>
          button(caption, () => draft(compose, api, { account: target.account, ...source }))));
        for (const [key, on, off] of [['seen', 'Mark read', 'Mark unread'], ['flagged', 'Flag', 'Unflag']]) triage.append(button(item[key] ? off : on, async node => {
          await change('flag', { flag: key, value: !item[key] }); node.textContent = item[key] ? off : on;
        }));
        for (const role of ['archive', 'trash']) if (folders.some(row => row.role === role)) triage.append(button(role === 'archive' ? 'Archive' : 'Trash', () => change('move', { role })));
        if (destination.options.length) triage.append(label('Destination', destination), button(folders.some(row => row.id === target.mailbox && row.role === 'trash') ?
          'Restore to selected mailbox' : 'Move to selected mailbox', () => change('move', { destination: destination.value })));
        preview.append(triage);
        if (!item.seen) void change('flag', { flag: 'seen', value: true });
      }
      reader.replaceChildren(preview); status.textContent = '';
      await paint();
    } catch (err) { if (own === opening) status.textContent = safeError(err); }
  }
  account.addEventListener('change', () => void mailboxes());
  box.addEventListener('change', () => { ++opening; reader.replaceChildren(); void load(); });
  void api.read(apiPath('accounts')).then(async data => {
    if (closed) return;
    accounts = data.accounts ?? [];
    account.replaceChildren(...accounts.map(row => new Option(`${row.name}${row.local ? '' : ' · Read-only'}`, row.name)));
    if (accounts.length) await mailboxes(); else status.textContent = 'No available mail accounts.';
  }).catch(error => { status.textContent = safeError(error); });
  controls();
  return { close() { closed = true; ++generation; ++opening; } };
}
