// Appended only to the disposable system-test bundle. Observe API dispatch,
// not OS clipboard contents or real popup/network behavior.
(() => {
  const aim = document.getElementById('helm-aim'), canvas = Module.canvas;
  const calls = [];
  const record = (...args) => { calls.push(args); aim.dataset.documentCalls = JSON.stringify(calls); };
  aim.dataset.documentCalls = '[]';
  let denyClipboard = false;
  Object.defineProperty(navigator, 'clipboard', {value:{writeText(text) {
    record('write', text);
    return denyClipboard ? Promise.reject(new Error('synthetic clipboard denial')) : Promise.resolve();
  }}});
  window.open = (...args) => { record('open', ...args); return null; };

  // pw provides trusted clicks. Use synthetic DOM pointer motion only for
  // drags, which the pw CLI cannot perform. No application entry points.
  window.addEventListener('hashchange', event => {
    const q = new URLSearchParams(new URL(event.newURL).hash.slice(1));
    if (!q.has('step')) return;
    if (q.has('denyClipboard')) denyClipboard = q.get('denyClipboard') === 'true';
    if (!q.has('drag')) return;
    const x = Number(q.get('x')), y = Number(q.get('y'));
    const [dx,dy] = q.get('drag').split(',').map(Number);
    const send = (type,i) => canvas.dispatchEvent(new MouseEvent(type,{
      clientX:x+dx*i/10, clientY:y+dy*i/10, button:0, buttons:type==='mouseup'?0:1,
      bubbles:true, cancelable:true, view:window
    }));
    send('mousemove',0);
    send('mousedown',0);
    for (let i=1;i<=10;i++) send('mousemove',i);
    send('mouseup',10);
  });
})();
