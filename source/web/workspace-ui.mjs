export function el(tag, text = '', ...children) {
  const node = document.createElement(tag);
  node.textContent = text ?? '';
  node.append(...children);
  return node;
}

export function button(label, click) {
  const node = el('button', label);
  node.type = 'button';
  node.addEventListener('click', async () => {
    if (node.disabled) return;
    node.disabled = true;
    try { await click(node); }
    finally { if (node.isConnected) node.disabled = false; }
  });
  return node;
}

export function select(label, choices, selected) {
  const input = el('select');
  input.setAttribute('aria-label', label);
  for (const value of choices) {
    const [id, name] = Array.isArray(value) ? value : [value, value];
    input.add(new Option(name, id));
  }
  if ([...input.options].some(option => option.value === selected)) input.value = selected;
  return input;
}

export const label = (text, input) => el('label', `${text} `, input);
export const group = (...children) => {
  const node = el('div', '', ...children);
  node.className = 'workspace-controls';
  return node;
};
export function live() {
  const node = el('p');
  node.setAttribute('role', 'status');
  return node;
}
export function panel(name, ...children) {
  const node = el('section', '', el('h2', name), ...children);
  node.className = 'workspace-panel';
  return node;
}
export function path(route, data = {}) {
  const query = new URLSearchParams(Object.entries(data).filter(([, value]) => value != null && value !== ''));
  return query.size ? `${route}?${query}` : route;
}
export function content(value) {
  if (typeof value === 'string') return value;
  if (Array.isArray(value)) return value.map(content).join(', ');
  return value?.email ?? value?.addr ?? value?.address ?? value?.name ?? '';
}
export const date = value => value && Number.isFinite(new Date(value).getTime()) ? new Date(value).toLocaleString() : '';
export const safeError = error => error?.message || 'NOC did not answer.';

export function confirmInline(root, caption) {
  return new Promise(resolve => {
    const focused = document.activeElement;
    const box = group(el('strong', caption));
    const choose = yes => { box.remove(); focused?.focus({ preventScroll: true }); resolve(yes); };
    box.append(button('Confirm', () => choose(true)), button('Keep unchanged', () => choose(false)));
    root.append(box);
    box.querySelector('button:last-child').focus();
    box.addEventListener('keydown', event => { if (event.key === 'Escape') { event.preventDefault(); choose(false); } });
  });
}

export function composer(api, { name, context, inputs = [], action, target, available = () => api.writable() }) {
  const status = live();
  const text = el('textarea');
  text.rows = 3;
  text.maxLength = 65536;
  const send = el('button', name);
  send.type = 'submit';
  let composing = false;
  text.value = api.draft(context) ?? '';
  const enabled = () => { send.disabled = !available() || !text.value.trim(); };
  enabled();
  text.addEventListener('compositionstart', () => { composing = true; });
  text.addEventListener('compositionend', () => { composing = false; enabled(); });
  text.addEventListener('input', () => { api.draft(context, text.value); enabled(); });
  const form = el('form', '', ...inputs, label(name, text), send, status);
  form.addEventListener('submit', async event => {
    event.preventDefault();
    if (send.disabled || composing || !available() || !text.value.trim()) return;
    const exact = text.value;
    text.disabled = send.disabled = true;
    status.textContent = 'Sending…';
    try {
      const result = await api.send(action, { ...target(), text: exact });
      status.textContent = api.outcome(result, action);
      if (result.state === 'accepted' && text.value === exact) { text.value = ''; api.draft(context, ''); }
    } catch (error) { status.textContent = safeError(error); }
    finally { text.disabled = false; enabled(); }
  });
  return form;
}
