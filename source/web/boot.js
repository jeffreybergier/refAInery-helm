'use strict';

var Module = {
  canvas: document.getElementById('canvas'),
  onRuntimeInitialized() { document.getElementById('status').textContent = ''; },
  onAbort() {
    document.getElementById('status').textContent = crossOriginIsolated ?
      'Could not start the Foundry preview.' :
      'The preview needs the same-origin isolation headers from its host.';
  },
};
