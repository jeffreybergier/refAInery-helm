import { leasePlayback, storageError } from './media-storage.mjs';

const [READY, STARTED, POSITION, PAUSED, ENDED, FAILED, INTERRUPTED, INTERRUPTION_ENDED, REMOTE] =
  Array.from({length: 9}, (_, i) => i);
const PLAY = 1, PAUSE = 2, SEEK = 4, PREV = 5, NEXT = 6, RATE = 7;
const AUDIO_ONLY = 8, FULLSCREEN = 9, FILL = 10;
function milliseconds(seconds) {
  const value = Math.round(seconds * 1000);
  return Number.isSafeInteger(value) && value >= 0 ? BigInt(value) : -1n;
}
const seconds = ms => Number(ms / 1000n) + Number(ms % 1000n) / 1000;

// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-018, RF-SW-MEDIA-HELM-022, RF-SW-MEDIA-HELM-023, RF-SW-MEDIA-HELM-024, RF-SW-MEDIA-HELM-025, scope=range_start, role=Implementation)
// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
export function createMediaPlayer(canvas, scope, emit, lease = leasePlayback) {
  let video, active, closed = false, foreground = !document.hidden;
  let surface = [0, 0, 0, 0, false];
  let now, publishedArtwork;
  const artwork = new Map();
  const system = navigator.mediaSession;

  function report(load, kind, serial = 0n, error = 0, command = 0, target = 0n) {
    const {video, id} = load;
    // The C callback may unload/close or issue a new command. Never invoke
    // it inline or keep a callback from a superseded load alive.
    const event = [kind, id, serial, milliseconds(video.currentTime), milliseconds(video.duration),
      video.playbackRate, error, command, target];
    queueMicrotask(() => {
      if (closed || active !== load || (kind === REMOTE && now?.id !== id)) return;
      emit(...event);
    });
  }

  function presentation(load) {
    const [x, y, w, h, visible] = surface;
    const {video} = load;
    const width = canvas.width, height = canvas.height;
    const show = visible && w > 0 && h > 0 && width > 0 && height > 0 && !load.audio && !load.podcast;
    if (!show && document.fullscreenElement === video) {
      document.exitFullscreen().catch(() => {});
    }
    Object.assign(video.style, {
      display: show ? 'block' : 'none',
      left: `${100 * x / (width || 1)}%`, top: `${100 * y / (height || 1)}%`,
      width: `${100 * w / (width || 1)}%`, height: `${100 * h / (height || 1)}%`,
      objectFit: load.fill ? 'cover' : 'contain',
    });
  }

  const handlers = [
    ['play', PLAY, 'play'], ['pause', PAUSE, 'pause'], ['seekto', SEEK, 'seek'],
    ['previoustrack', PREV, 'prev'], ['nexttrack', NEXT, 'next'],
  ];

  function publishMetadata(force) {
    if (!system || !globalThis.MediaMetadata) return;
    const src = now?.artworkKey && [...artwork.values()].find(a => a.key === now.artworkKey)?.src;
    if (!force && src === publishedArtwork) return;
    publishedArtwork = src;
    try {
      system.metadata = now ? new MediaMetadata({title: now.title, artist: now.channel,
        artwork: src ? [{src, type: 'image/png'}] : []}) : null;
    } catch { /* Platform has no usable metadata surface. */ }
  }

  function metadata(value) {
    const previous = now;
    now = value;
    if (!system) return;
    publishMetadata(value?.id !== previous?.id || value?.title !== previous?.title ||
      value?.channel !== previous?.channel);
    for (const [action, command, capability] of handlers) {
      if (previous?.id === value?.id && previous?.[capability] === value?.[capability]) continue;
      try {
        system.setActionHandler(action, value?.[capability] ? details => {
          const load = active;
          if (!load || now?.id !== value.id || load.id !== value.id || !now[capability]) return;
          const target = command === SEEK ? milliseconds(details.seekTime) : 0n;
          if (target >= 0n) report(load, REMOTE, 0n, 0, command, target);
        } : null);
      } catch { /* unsupported OS action */ }
    }
    if (!value || previous?.playing !== value.playing || previous?.id !== value.id)
      system.playbackState = value ? (value.playing ? 'playing' : 'paused') : 'none';
    if (!value || previous?.position !== value.position || previous?.duration !== value.duration ||
        previous?.rate !== value.rate || previous?.id !== value.id) {
      try {
        if (value?.duration > 0n && value.position >= 0n && value.position <= value.duration)
          system.setPositionState({duration: seconds(value.duration), position: seconds(value.position),
            playbackRate: value.rate});
        else system.setPositionState();
      } catch { /* not exposed or no valid timing */ }
    }
  }

  function unload(id) {
    if (!active || active.id !== id) return;
    const load = active;
    active = undefined;
    if (now?.id === id) metadata(null);
    load.listeners.abort();
    const {url} = load;
    if (document.fullscreenElement === video) document.exitFullscreen().catch(() => {});
    video.style.display = 'none';
    video.pause();
    video.removeAttribute('src');
    // Reset the old resource (including its queued media events) before
    // installing any listeners for a new load. Retain no blob between loads.
    video.load();
    if (url) URL.revokeObjectURL(url);
    load.release?.();
  }

  function load(id, copy, start) {
    if (closed) return;
    if (active) unload(active.id);
    if (!video) {
      // Some browsers authorize playback per element. Keep that transport
      // across queue loads, even though each lease and load ID is independent.
      video = document.createElement('video');
      video.playsInline = true;
      video.preload = 'auto';
      video.className = 'helm-media-surface';
      canvas.after(video);
    }
    const state = active = {id, video, podcast: copy?.key?.[0] === 'podcast',
      listeners: new AbortController()};
    if (state.podcast) video.playbackRate = 1;
    const listen = (name, fn) => video.addEventListener(name, fn, {signal: state.listeners.signal});
    document.addEventListener('fullscreenchange', () => {
      const entered = document.fullscreenElement === video;
      if (state.fullscreen && !entered) report(state, REMOTE, 0n, 0, FULLSCREEN);
      state.fullscreen = entered;
    }, {signal: state.listeners.signal});
    const fail = (error, serial = 0n) => {
      if (state.failed) return;
      state.failed = true;
      report(state, FAILED, serial, error);
    };
    const ready = () => {
      if (state.failed || state.ready) return;
      state.ready = true;
      report(state, READY);
    };
    listen('loadedmetadata', () => {
      try {
        const duration = milliseconds(video.duration);
        if (duration === -1n || duration === 0n) { fail(-11); return; }
        const target = start < duration ? start : duration;
        if (target > 0n) video.currentTime = seconds(target);
        if (!video.seeking) ready();
      } catch { fail(-11); }
    });
    listen('seeked', () => {
      if (!state.ready) { ready(); return; }
      const serial = state.seek;
      state.seek = undefined;
      report(state, POSITION, serial);
    });
    listen('timeupdate', () => {
      if (state.ready && !video.seeking && !video.paused && !video.ended) report(state, POSITION);
    });
    listen('pause', () => {
      if (video.ended || !video.paused || !state.ready || state.pausePending) return;
      state.wantsPlay = false;
      state.interrupted = true;
      report(state, INTERRUPTED);
      if (foreground) {
        // No OS interruption-ended notification in an active browser tab.
        // Permit a later explicit Play, but never authorize automatic resume.
        state.interrupted = false;
        report(state, INTERRUPTION_ENDED);
      }
    });
    listen('ended', () => {
      if (!state.ready || state.failed || !video.ended || video.error || state.finished) return;
      // Moving the podcast playhead to EOF is not listening to EOF. Require
      // both a live playback intent and movement after the last seek/play.
      if (state.podcast && (!state.wantsPlay || video.seeking || state.seek !== undefined ||
          video.currentTime <= state.anchor)) return;
      if (state.podcast && state.play) {
        report(state, STARTED, state.play.serial);
        state.play = undefined;
      }
      state.finished = true;
      report(state, ENDED);
    });
    listen('error', () => {
      const serial = state.seek ?? state.play?.serial ?? 0n;
      state.seek = state.play = undefined;
      fail(-11, serial);
    });
    presentation(state);
    Promise.resolve().then(() => active === state && lease(scope, copy)).then(local => {
      if (active !== state) { local?.release?.(); return; }
      state.release = local.release;
      state.url = URL.createObjectURL(local instanceof Blob ? local : local.blob);
      video.src = state.url;
    }).catch(error => {
      state.release?.();
      state.release = undefined;
      fail(storageError(error));
    });
  }

  function control(id, serial, kind, position, rate, enabled) {
    const state = active;
    if (!state || state.id !== id) return -7;
    if (state.failed) return -9;
    const {video} = state;
    const fail = error => report(state, FAILED, serial, error);
    if (!state.ready && kind !== AUDIO_ONLY && kind !== FILL) return -6;
    try {
      switch (kind) {
        case PLAY: {
          if (state.play) return -6;
          state.interrupted = false;
          state.wantsPlay = true;
          state.finished = false;
          state.anchor = video.currentTime === video.duration ? 0 : video.currentTime;
          const pending = state.play = {serial};
          // Do not await or proxy before play(): this call uses the SDL
          // input turn's activation if still available.
          Promise.resolve(video.play()).then(() => {
            if (state.play !== pending) return;
            state.play = undefined;
            if (!video.paused) report(state, STARTED, serial);
            else { state.wantsPlay = false; fail(-7); }
          }, error => {
            if (state.play !== pending) return;
            state.play = undefined;
            state.wantsPlay = false;
            fail(error.name === 'NotAllowedError' ? -4 : -9);
          });
          break;
        }
        case PAUSE:
          state.wantsPlay = false;
          if (!video.paused) {
            state.pausePending = true;
            video.addEventListener('pause', () => { state.pausePending = false; },
              {once: true, signal: state.listeners.signal});
          }
          video.pause();
          report(state, PAUSED, serial);
          break;
        case SEEK: {
          if (state.seek !== undefined || video.seeking) return -6;
          const duration = milliseconds(video.duration);
          const target = duration >= 0n && position > duration ? duration : position;
          state.anchor = seconds(target);
          video.currentTime = state.anchor;
          if (video.seeking) state.seek = serial;
          else report(state, POSITION, serial);
          break;
        }
        case RATE: video.playbackRate = rate; report(state, POSITION, serial); break;
        case AUDIO_ONLY: state.audio = enabled; presentation(state); break;
        case FILL: state.fill = enabled; presentation(state); break;
        case FULLSCREEN:
          if (enabled && (state.audio || state.podcast ||
              video.style.display === 'none' || !video.requestFullscreen)) return -10;
          if (enabled) video.requestFullscreen().catch(() => fail(-4));
          else if (document.fullscreenElement === video) document.exitFullscreen().catch(() => fail(-9));
          break;
        default: return -1;
      }
      return 0;
    } catch (error) {
      return error.name === 'NotSupportedError' ? -10 : -9;
    }
  }

  return {
    load, control, unload,
    surface(...rect) { surface = rect; if (active) presentation(active); },
    now: metadata,
    artwork(slot, key, src) {
      if (src && key) artwork.set(slot, {key, src});
      else artwork.delete(slot);
      publishMetadata(false);
    },
    foreground(value) {
      if (value && !foreground && active?.interrupted) {
        active.interrupted = false;
        // The browser supplies no permission to resume after a forced pause.
        report(active, INTERRUPTION_ENDED);
      }
      foreground = value;
    },
    close() {
      closed = true;
      if (active) unload(active.id);
      video?.remove();
      video = undefined;
      if (now) metadata(null);
      artwork.clear();
    },
  };
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)
// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-018, RF-SW-MEDIA-HELM-022, RF-SW-MEDIA-HELM-023, RF-SW-MEDIA-HELM-024, RF-SW-MEDIA-HELM-025, scope=range_end)
