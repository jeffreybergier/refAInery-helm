
// Test page only. pw clicks the center of a selector, not an (x,y). Give it
// a movable 2px ancestor; the fixed application stays put and the browser's
// normal hit testing targets the real canvas or textarea, never a proxy button.
(() => {
  const canvas = Module.canvas, viewport = canvas.parentElement;
  const aim = document.createElement('div');
  aim.id = 'helm-aim';
  Object.assign(aim.style, {position:'absolute', width:'2px', height:'2px'});
  Object.assign(viewport.style, {position:'fixed', left:'0', top:'0', width:'min(390px, 100vw)', height:'min(640px, 100dvh)'});
  viewport.before(aim);
  aim.append(viewport);
  canvas.addEventListener('click', e => {
    aim.dataset.trusted = String(e.isTrusted);
    aim.dataset.click = `${e.clientX},${e.clientY}`;
  });
  // Only raw browser geometry and DOM input absent from pw's CLI. No SDL
  // entry points, screen names, element IDs, or business operations here.
  Module.ignoreInputFragment = hash => new URLSearchParams(hash.slice(1)).has('step');
  window.addEventListener('hashchange', event => {
    const q = new URLSearchParams(location.hash.slice(1));
    if (!q.has('step')) return;
    history.replaceState(null,'',event.oldURL);
    const x = Number(q.get('x')), y = Number(q.get('y'));
    if (q.has('width')) viewport.style.width = `min(${Number(q.get('width'))}px, 100vw)`;
    if (q.has('x')) {
      delete aim.dataset.click;
      Object.assign(aim.style, {left:`${x-1}px`, top:`${y-1}px`});
    }
    if (q.has('wheel')) {
      const point = {clientX:x, clientY:y, bubbles:true, cancelable:true};
      canvas.dispatchEvent(new MouseEvent('mousemove', point));
      canvas.dispatchEvent(new WheelEvent('wheel', {...point, deltaY:Number(q.get('wheel'))}));
    }
    const field = document.activeElement;
    if ((field instanceof HTMLTextAreaElement || field instanceof HTMLInputElement) && q.has('ime')) {
      const data = q.get('value');
      if (q.get('ime') === 'start') field.dispatchEvent(new CompositionEvent('compositionstart', {bubbles:true}));
      field.value = data;
      field.dispatchEvent(new InputEvent('input', {bubbles:true, isComposing:true, data}));
      if (q.get('ime') === 'end') field.dispatchEvent(new CompositionEvent('compositionend', {bubbles:true, data}));
    }
    aim.dataset.step = q.get('step');
  });
})();
