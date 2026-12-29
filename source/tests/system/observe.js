
// Test bundle only. Observe successful SDL text copies, controls, and final pixels.
// The bridge has no accessors for the application store and exports no commands.
Module.probe = (() => {
  const canvas = Module.canvas;
  const copy = document.createElement('canvas');
  copy.id = 'helm-frame';
  copy.hidden = true;
  document.body.append(copy);
  const ctx = copy.getContext('2d', {willReadFrequently:true});
  let state, pane;
  return {
    begin(frame, width, height, leaf, photo) {
      state = {frame, width, height, leaf, photo:!!photo, panes:[], controls:[], labels:[]};
    },
    pane(screen, x, width, top, height, pos, bar) {
      pane = {screen, x, width, top, height, pos, bar};
      state.panes.push(pane);
    },
    overlay() {
      pane = {screen:state.leaf, x:0};
      state.controls = [];
    },
    control(text, id, x, y, w, h, disabled, selected) {
      state.controls.push({screen:pane.screen, text, id, x:x+pane.x, y, w, h, disabled:!!disabled, selected:!!selected});
    },
    text(text, x, y, w, h, size, pixels) {
      state.labels.push({screen:pane.screen, text, x:x+pane.x, y, w, h, size, pixels});
    },
    metrics(prepare,draw,misses,work) {
      state.metrics = {prepare,draw,misses,work,time:performance.now()};
    },
    present(moving) {
      // WebGL's back buffer is not preserved after the current animation frame.
      if (copy.width !== canvas.width) copy.width = canvas.width;
      if (copy.height !== canvas.height) copy.height = canvas.height;
      // Transparent player pixels must replace, not blend with, the last frame.
      ctx.globalCompositeOperation = 'copy';
      ctx.drawImage(canvas, 0, 0);
      state.moving = !!moving;
      state.ratio = copy.width / state.width;
      copy.dataset.state = JSON.stringify(state);
      copy.dataset.firstFrame ??= copy.dataset.state;
    },
  };
})();
