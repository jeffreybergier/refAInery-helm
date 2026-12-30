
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
    if (q.has('height')) viewport.style.height = `min(${Number(q.get('height'))}px, 100dvh)`;
    if (q.has('x')) {
      delete aim.dataset.click;
      Object.assign(aim.style, {left:`${x-1}px`, top:`${y-1}px`});
    }
    if (q.has('wheel')) {
      const point = {clientX:x, clientY:y, bubbles:true, cancelable:true};
      if (!q.has('noMotion')) canvas.dispatchEvent(new MouseEvent('mousemove', point));
      const wheel=()=>canvas.dispatchEvent(new WheelEvent('wheel', {...point, deltaY:Number(q.get('wheel')),
        deltaX:Number(q.get('wheelX')), shiftKey:q.has('shift')}));
      const frames=Math.min(240,Number(q.get('frames')));
      if (q.has('staleShift')) {
        // A missed keyup (e.g. focus moved to the editor) must not remap this wheel.
        const key={key:'Shift', code:'ShiftLeft', bubbles:true};
        canvas.dispatchEvent(new KeyboardEvent('keydown',{...key,shiftKey:true}));
        wheel();
        setTimeout(()=>canvas.dispatchEvent(new KeyboardEvent('keyup',key)),300);
      } else if (!frames) wheel();
      else {
        const samples=[];
        const target=document.getElementById('helm-frame');
        delete aim.dataset.samples;
        let last=0;
        function tick() {
          const s=JSON.parse(target.dataset.state);
          const pane=s.panes.find(p=>p.screen===s.leaf);
          if (last && s.frame!==last) samples.push({...s.metrics,pos:pane.pos,
            rows:s.labels.filter(l=>l.screen===s.leaf && l.size===17 && l.y>pane.top).length});
          last=s.frame;
          if (samples.length>=frames || performance.now()-start>8000) {
            aim.dataset.samples=JSON.stringify(samples);
            return;
          }
          wheel(); requestAnimationFrame(tick);
        }
        const start=performance.now();
        requestAnimationFrame(tick);
      }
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
