#include "media_session.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#define TICK_MS INT64_C(5000)

struct RFMediaSession {
  RFMediaPlayer *player;
  RFMediaObserveFn observe;
  RFMediaLocalFailureFn local_failure;
  void *context;
  /* One snapshot, stored either as playable copies or compact episode IDs. */
  RFMediaEntry *queue;
  RFPodcastSlot *episodes;
  RFMediaEntry resolved;
  int was_playing;
  RFMediaSessionView view;
  RFMediaResult admission;
  uint64_t id, serial, pending, sequence;
  struct { uint64_t serial; int previous; } presentation[3];
  RFMediaCommandKind pending_kind;
  int loaded, ready, wants_play, interrupted, played, started;
  int64_t last_sample, seek_origin;
  RFMediaPodcastOps podcast;
  RFMediaObservation checkpoint;
  int checkpoint_pending, pinned, advance, seek_end;
};

static _Atomic(uint64_t) last_id;

static int text(const char *s, size_t cap, int required)
{
  return (!required || *s) && memchr(s, 0, cap) != NULL;
}

static int key(const RFMediaKey *k, int required)
{
  return text(k->scope, sizeof k->scope, required) && text(k->id, sizeof k->id, required) &&
         (!!*k->scope == !!*k->id);
}

static int valid(const RFMediaEntry *e)
{
  return key(&e->occurrence, 0) && key(&e->label.item, 1) && key(&e->label.artwork, 0) &&
         key(&e->copy.item, 1) && key(&e->copy.representation, 1) &&
         !strcmp(e->label.item.scope, e->copy.item.scope) &&
         !strcmp(e->label.item.id, e->copy.item.id) &&
         text(e->label.title, sizeof e->label.title, 0) &&
         text(e->label.channel, sizeof e->label.channel, 0) &&
         text(e->copy.revision, sizeof e->copy.revision, 1) &&
         text(e->copy.mime, sizeof e->copy.mime, 1) && e->copy.bytes &&
         text(e->viewing_basis, sizeof e->viewing_basis, 0) &&
         e->duration_ms >= -1 && e->bookmark_ms >= -1;
}

static int eligible(int64_t position, int64_t duration)
{
  if (duration <= RF_MEDIA_SHORT_MS || position <= duration / 10) return 0;
  /* ceil(0.9 * duration), without overflow or floating-point rounding. */
  return position < duration - duration / 10;
}

// @relation(RF-SW-REC-POD-004, scope=range_start, role=Implementation)
static int flush_checkpoint(RFMediaSession *s)
{
  if (!s->checkpoint_pending) return 1;
  RFMediaResult r = s->observe(s->context, &s->checkpoint);
  if (r != RF_MEDIA_OK && r != RF_MEDIA_PENDING) {
    s->view.checkpoint_error = r < 0 ? r : RF_MEDIA_IO;
    return 0;
  }
  s->view.checkpoint_error = RF_MEDIA_OK;
  s->checkpoint_pending = 0;
  return 1;
}
// @relation(RF-SW-REC-POD-004, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-027, RF-SW-REC-POD-004, scope=range_start, role=Implementation)
static void observe(RFMediaSession *s, RFMediaObservationKind kind)
{
  if (!s->observe || !s->view.entry || !s->played) return;
  RFMediaSessionView *v = &s->view;
  if (v->podcast && kind != RF_MEDIA_OBS_COMPLETE) {
    /* Unchanged lifecycle samples must not become new outbox operations.
     * A seek back to the last checkpoint can still be a real move. */
    int moved = kind == RF_MEDIA_OBS_SEEK && v->position_ms != s->seek_origin;
    if (v->position_ms < 0 || (!moved && v->position_ms == s->last_sample)) return;
  }
  RFMediaObservation o = {.kind = kind, .item = v->entry->label.item,
      .play_id = s->id, .sequence = ++s->sequence, .position_ms = v->position_ms,
      .duration_ms = v->duration_ms, .observed_unix_ms = -1};
  struct timeval tv;
  if (gettimeofday(&tv, NULL) == 0)
    o.observed_unix_ms = (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
  memcpy(o.basis, v->entry->viewing_basis, sizeof o.basis);
  if (kind == RF_MEDIA_OBS_COMPLETE) o.bookmark = RF_MEDIA_BOOKMARK_CLEAR;
  else if (v->position_ms < 0) o.bookmark = RF_MEDIA_BOOKMARK_KEEP;
  else if (v->podcast) o.bookmark = RF_MEDIA_BOOKMARK_SET;
  else if (v->duration_ms < 0) o.bookmark = RF_MEDIA_BOOKMARK_KEEP;
  else o.bookmark = eligible(v->position_ms, v->duration_ms) ?
      RF_MEDIA_BOOKMARK_SET : RF_MEDIA_BOOKMARK_CLEAR;
  if (v->podcast) {
    int64_t bookmark = kind == RF_MEDIA_OBS_COMPLETE ? 0 : o.position_ms;
    if (s->episodes) s->episodes[v->index].bookmark_ms = bookmark;
    else s->queue[v->index].bookmark_ms = bookmark;
    /* An unsaved position can be replaced by a newer actual position or
     * completion. Once admitted, only the durable outbox may retry it. */
    s->checkpoint = o;
    s->checkpoint_pending = 1;
    (void)flush_checkpoint(s);
  } else {
    RFMediaResult result = s->observe(s->context, &o);
    if (result != RF_MEDIA_OK && result != RF_MEDIA_PENDING) s->admission = result;
  }
  s->last_sample = v->position_ms;
}
// @relation(RF-SW-MEDIA-HELM-027, RF-SW-REC-POD-004, scope=range_end)

static void unload(RFMediaSession *s)
{
  if (s->loaded) rf_media_player_unload(s->player, s->id);
  if (s->pinned) s->podcast.pin(s->context, "");
  s->pinned = s->seek_end = 0;
  s->loaded = s->ready = s->started = s->played = s->interrupted = 0;
  s->pending = 0;
  memset(s->presentation, 0, sizeof s->presentation);
}

// @relation(RF-SW-MEDIA-HELM-017, RF-SW-MEDIA-HELM-020, RF-SW-MEDIA-HELM-025, scope=range_start, role=Implementation)
static void publish(RFMediaSession *s)
{
  RFMediaSessionView *v = &s->view;
  /* Platform callbacks may arrive while the UI is asleep. Timestamp the
   * transition, not the first foreground poll or presentation dismissal. */
  if (s->was_playing && v->entry && v->state != RF_MEDIA_PLAYING)
    v->recent_until = (int64_t)time(NULL) + 3600;
  s->was_playing = v->state == RF_MEDIA_PLAYING;
  if (!v->entry) {
    rf_media_player_now(s->player, NULL);
    return;
  }
  int long_item = v->duration_ms > RF_MEDIA_SHORT_MS;
  int position_known = v->position_ms >= 0;
  v->can_seek = s->ready && !s->interrupted && v->duration_ms > 0 && position_known;
  int navigable = !s->interrupted;
  v->can_prev = navigable && (v->podcast || long_item ? v->can_seek && v->position_ms > 0 :
      v->index > 0 || (v->duration_ms >= 0 && v->can_seek && v->position_ms > RF_MEDIA_RESTART_MS));
  v->can_next = navigable && (v->podcast || long_item ? v->can_seek && v->position_ms < v->duration_ms :
      v->index + 1 < v->count);
  RFMediaNow n = {.load_id = s->id, .label = v->entry->label, .position_ms = v->position_ms,
      .duration_ms = v->duration_ms, .rate = v->rate, .playing = v->state == RF_MEDIA_PLAYING,
      .can_play = !s->wants_play || v->state == RF_MEDIA_SESSION_FAILED ||
          v->state == RF_MEDIA_SESSION_COMPLETE,
      .can_pause = s->wants_play && (s->loaded || s->interrupted),
      .can_seek = v->can_seek, .can_prev = v->can_prev, .can_next = v->can_next};
  rf_media_player_now(s->player, &n);
}
// @relation(RF-SW-MEDIA-HELM-017, RF-SW-MEDIA-HELM-020, RF-SW-MEDIA-HELM-025, scope=range_end)

static RFMediaResult fail(RFMediaSession *s, RFMediaResult error)
{
  observe(s, RF_MEDIA_OBS_LEAVE);
  unload(s);
  s->wants_play = 0;
  s->view.state = RF_MEDIA_SESSION_FAILED;
  s->view.error = error < 0 ? error : RF_MEDIA_IO;
  publish(s);
  return s->view.error;
}

// @relation(RF-SW-MEDIA-HELM-013, RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-023, scope=range_start, role=Implementation)
static RFMediaResult preparation_failed(RFMediaSession *s, RFMediaResult r)
{
  if (s->local_failure && (r == RF_MEDIA_MISSING || r == RF_MEDIA_CORRUPT))
    s->local_failure(s->context, &s->view.entry->copy, r);
  return fail(s, r);
}
// @relation(RF-SW-MEDIA-HELM-013, RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-023, scope=range_end)

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
static RFMediaResult resolve_episode(RFMediaSession *s, size_t index, RFMediaEntry *entry)
{
  const RFPodcastSlot *slot = &s->episodes[index];
  *entry = (RFMediaEntry){0};
  RFMediaResult r = s->podcast.lookup(s->context, slot->id, entry);
  if (r != RF_MEDIA_OK || !key(&entry->label.item, 1) ||
      strcmp(entry->label.item.scope, "podcast") || strcmp(entry->label.item.id, slot->id)) {
    *entry = (RFMediaEntry){.label.item.scope="podcast"};
    strcpy(entry->label.item.id, slot->id);
    return r < 0 ? r : RF_MEDIA_MISSING;
  }
  entry->bookmark_ms = slot->bookmark_ms;
  return RF_MEDIA_OK;
}

#if defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)
static void reserve_local_successor(RFMediaSession *s)
{
  if (!s->view.podcast || !s->wants_play || !rf_media_player_can_reserve(s->player)) return;
  RFMediaEntry entry;
  RFMediaCopy copy = {0};
  if (s->episodes && s->view.index + 1 < s->view.count &&
      resolve_episode(s, s->view.index + 1, &entry) == RF_MEDIA_OK &&
      s->podcast.prepare(s->context, &entry, &copy, 0) == RF_MEDIA_OK) {
    entry.copy = copy;
    if (valid(&entry) && !strcmp(copy.representation.scope, "podcast") &&
        !strncmp(copy.mime, "audio/", 6)) {
      rf_media_player_reserve(s->player, &copy);
      return;
    }
  }
  rf_media_player_reserve(s->player, NULL);
}
#endif

static RFMediaResult prepare_podcast(RFMediaSession *s, int request)
{
  RFMediaEntry *e = s->episodes ? &s->resolved : &s->queue[s->view.index];
  RFMediaCopy copy = {0};
  RFMediaResult r = s->podcast.prepare(s->context, e, &copy, request);
  if (r == RF_MEDIA_PENDING) { publish(s); return RF_MEDIA_OK; }
  if (r != RF_MEDIA_OK) return fail(s, r);
  e->copy = copy;
  if (!valid(e) || strncmp(copy.mime, "audio/", 6)) return fail(s, RF_MEDIA_CORRUPT);
  int64_t start = e->bookmark_ms > 0 ? e->bookmark_ms : 0;
  if (e->duration_ms > 0 && start > e->duration_ms) start = e->duration_ms;
  r = rf_media_player_load(s->player, s->id, &copy, start);
  if (r != RF_MEDIA_OK && r != RF_MEDIA_PENDING) return preparation_failed(s, r);
  s->loaded = 1;
  publish(s);
  return RF_MEDIA_OK;
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-015, RF-SW-MEDIA-HELM-021, RF-SW-MEDIA-HELM-022, RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
static RFMediaResult select_entry(RFMediaSession *s, size_t index, int resume, int play)
{
  observe(s, RF_MEDIA_OBS_LEAVE);
  if (!flush_checkpoint(s)) return s->view.checkpoint_error;
  unload(s);
  s->id = atomic_fetch_add_explicit(&last_id, 1, memory_order_relaxed) + 1;
  s->serial = s->sequence = 0;
  s->last_sample = -1;
  s->wants_play = play;
  RFMediaSessionView *v = &s->view;
  v->entry = s->episodes ? &s->resolved : &s->queue[index];
  v->index = index;
  v->position_ms = -1;
  v->duration_ms = -1;
  v->rate = 1;
  v->error = RF_MEDIA_OK;
  v->state = RF_MEDIA_LOADING;
  v->podcast = s->episodes || !strcmp(v->entry->label.item.scope, "podcast");
  if (v->podcast) {
    if (s->episodes) {
      if (!resume) s->episodes[index].bookmark_ms = 0;
      RFMediaResult r = resolve_episode(s, index, &s->resolved);
      if (r != RF_MEDIA_OK) return fail(s, r);
    } else if (!resume) s->queue[index].bookmark_ms = 0;
    s->podcast.pin(s->context, v->entry->label.item.id);
    s->pinned = 1;
    return prepare_podcast(s, 1);
  }
  int64_t bookmark = v->entry->bookmark_ms;
  RFMediaResult r = rf_media_player_load(s->player, s->id, &v->entry->copy,
      resume && eligible(bookmark, v->entry->duration_ms) ? bookmark : 0);
  if (r != RF_MEDIA_OK && r != RF_MEDIA_PENDING) return preparation_failed(s, r);
  s->loaded = 1;
  publish(s);
  return RF_MEDIA_OK;
}
// @relation(RF-SW-MEDIA-HELM-015, RF-SW-MEDIA-HELM-021, RF-SW-MEDIA-HELM-022, RF-SW-HELM-POD-003, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-018, scope=range_start, role=Implementation)
static int *presentation_flag(RFMediaSession *s, RFMediaCommandKind kind)
{
  switch (kind) {
    case RF_MEDIA_AUDIO_ONLY: return &s->view.audio_only;
    case RF_MEDIA_FULLSCREEN: return &s->view.fullscreen;
    case RF_MEDIA_FILL: return &s->view.fill;
    default: return NULL;
  }
}

static RFMediaResult control(RFMediaSession *s, const RFMediaCommand *c)
{
  int *presentation = presentation_flag(s, c->kind);
  if (!s->loaded || (!presentation && !s->ready)) return RF_MEDIA_BUSY;
  if (!presentation && s->pending && c->kind != RF_MEDIA_PAUSE) return RF_MEDIA_BUSY;
  uint64_t serial = ++s->serial;
  RFMediaResult r = rf_media_player_control(s->player, s->id, serial, c);
  if (r != RF_MEDIA_OK) return r;
  if (presentation) {
    size_t i = (size_t)(c->kind - RF_MEDIA_AUDIO_ONLY);
    s->presentation[i].serial = serial;
    s->presentation[i].previous = *presentation;
    *presentation = !!c->enabled;
  } else {
    s->pending = serial;
    s->pending_kind = c->kind;
    if (s->view.podcast && c->kind == RF_MEDIA_SEEK) {
      s->seek_origin = s->view.position_ms;
      s->seek_end = c->position_ms >= s->view.duration_ms;
    }
  }
  return RF_MEDIA_OK;
}
// @relation(RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-018, scope=range_end)

static RFMediaResult play_pause(RFMediaSession *s, RFMediaCommandKind kind)
{
  int play = kind == RF_MEDIA_PLAY;
  if (s->interrupted || !s->ready) {
    s->wants_play = play;
    return RF_MEDIA_OK;
  }
  if ((!s->pending || s->pending_kind == kind) && s->wants_play == play)
    return RF_MEDIA_OK;
  RFMediaResult r = control(s, &(RFMediaCommand){.kind = kind});
  if (r == RF_MEDIA_OK) {
    s->wants_play = play;
    if (s->view.error == RF_MEDIA_DENIED) s->view.error = RF_MEDIA_OK;
  }
  return r;
}

/* An activation denial leaves the ready browser source intact, so a later
 * explicit Play can call video.play() in the actual user input turn. */
static void play_denied(RFMediaSession *s)
{
  s->wants_play = 0;
  s->view.state = RF_MEDIA_SESSION_PAUSED;
  s->view.error = RF_MEDIA_DENIED;
}

static void request_play(RFMediaSession *s)
{
  RFMediaResult r = control(s, &(RFMediaCommand){.kind = RF_MEDIA_PLAY});
  if (r == RF_MEDIA_DENIED) play_denied(s);
  else if (r != RF_MEDIA_OK) fail(s, r);
}

static void stop(RFMediaSession *s)
{
  observe(s, RF_MEDIA_OBS_STOP);
  unload(s);
  s->wants_play = s->advance = 0;
  (void)flush_checkpoint(s);
  free(s->queue);
  free(s->episodes);
  s->queue = NULL;
  s->episodes = NULL;
  s->view = (RFMediaSessionView){.state = RF_MEDIA_IDLE, .position_ms = -1,
      .duration_ms = -1, .rate = 1, .checkpoint_error = s->view.checkpoint_error};
  publish(s);
}

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
RFMediaResult rf_media_session_step(RFMediaSession *s, int direction)
{
  if (!s || (direction != -1 && direction != 1)) return RF_MEDIA_INVALID;
  RFMediaSessionView *v = &s->view;
  if (!v->entry || (direction < 0 ? !v->index : v->index + 1 >= v->count)) return RF_MEDIA_EMPTY;
  if (s->interrupted || s->advance) return RF_MEDIA_BUSY;
  return select_entry(s, direction < 0 ? v->index - 1 : v->index + 1, 1, s->wants_play);
}

int64_t rf_media_skip_target(const RFMediaSessionView *v, int forward)
{
  if (!v || !v->can_seek) return -1;
  int64_t p = v->position_ms, seconds = v->podcast ? 15 : 30;
  int64_t delta = seconds * (forward ? 2000 : 1000);
  if (forward) return v->duration_ms - p < delta ? v->duration_ms : p + delta;
  return p > delta ? p - delta : 0;
}

static RFMediaResult previous_next(RFMediaSession *s, int next)
{
  RFMediaSessionView *v = &s->view;
  if (!(next ? v->can_next : v->can_prev)) return RF_MEDIA_EMPTY;
  int64_t target = 0;
  if (v->podcast || v->duration_ms > RF_MEDIA_SHORT_MS) {
    target = rf_media_skip_target(v, next);
  } else if (next || v->duration_ms < 0 || !v->can_seek || v->position_ms <= RF_MEDIA_RESTART_MS) {
    return rf_media_session_step(s, next ? 1 : -1);
  }
  return control(s, &(RFMediaCommand){.kind = RF_MEDIA_SEEK, .position_ms = target});
}

RFMediaResult rf_media_session_command(RFMediaSession *s, const RFMediaCommand *command)
{
  if (!s || !command || command->kind <= RF_MEDIA_START || command->kind > RF_MEDIA_FILL ||
      (command->kind == RF_MEDIA_RATE && (!isfinite(command->rate) || command->rate <= 0)) ||
      (command->kind == RF_MEDIA_SEEK && command->position_ms < 0)) return RF_MEDIA_INVALID;
  RFMediaCommand c = *command;
  RFMediaSessionView *v = &s->view;
  if (c.kind == RF_MEDIA_STOP) { stop(s); return RF_MEDIA_OK; }
  if (!v->entry) return RF_MEDIA_EMPTY;
  RFMediaResult result;
  switch (c.kind) {
    case RF_MEDIA_PLAY:
      if (v->podcast && (s->advance || (!s->loaded && s->pinned))) return RF_MEDIA_BUSY;
      if (!s->loaded || (v->podcast && v->state == RF_MEDIA_SESSION_PAUSED &&
          (s->seek_end || (v->duration_ms > 0 && v->position_ms >= v->duration_ms)))) {
        if (v->podcast && !flush_checkpoint(s)) return v->checkpoint_error;
        return select_entry(s, v->index, v->podcast && !s->loaded, 1);
      }
      /* fall through */
    case RF_MEDIA_PAUSE: result = play_pause(s, c.kind); break;
    case RF_MEDIA_PREV: case RF_MEDIA_NEXT: return previous_next(s, c.kind == RF_MEDIA_NEXT);
    case RF_MEDIA_SEEK:
      if (!v->can_seek) return RF_MEDIA_BUSY;
      if (c.position_ms > v->duration_ms) c.position_ms = v->duration_ms;
      result = control(s, &c);
      break;
    case RF_MEDIA_RATE:
      if (c.rate < .5 || c.rate > 3.) return RF_MEDIA_INVALID;
      if (s->interrupted) return RF_MEDIA_BUSY;
      result = control(s, &c);
      break;
    default:
      if (v->podcast) return RF_MEDIA_UNSUPPORTED;
      result = control(s, &c);
      break;
  }
  if (result < 0 && result != RF_MEDIA_BUSY) v->error = result;
  publish(s);
  return result;
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)

static void sample(RFMediaSessionView *v, const RFMediaPlayerEvent *e)
{
  if (e->duration_ms >= 0) v->duration_ms = e->duration_ms;
  if (e->position_ms >= 0) v->position_ms = e->position_ms;
  if (v->duration_ms >= 0 && v->position_ms > v->duration_ms)
    v->position_ms = v->duration_ms;
  if (isfinite(e->rate) && e->rate > 0 && (!v->podcast || (e->rate >= .5 && e->rate <= 3.)))
    v->rate = e->rate;
}

// @relation(RF-SW-HELM-POD-003, RF-SW-REC-POD-004, scope=range_start, role=Implementation)
static void finish_entry(RFMediaSession *s)
{
  s->advance = s->view.index + 1 < s->view.count;
  if (s->view.podcast) s->played = 1; /* Genuine end of a sub-sample episode. */
  observe(s, RF_MEDIA_OBS_COMPLETE);
  unload(s);
  s->view.state = RF_MEDIA_SESSION_COMPLETE;
  s->wants_play = 0;
  /* Start an admitted successor even when the platform has paused drawing.
   * The regular UI poll handles pending bytes and failed outbox admissions. */
  if (s->advance && !s->checkpoint_pending) rf_media_session_update(s);
}
// @relation(RF-SW-HELM-POD-003, RF-SW-REC-POD-004, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-023, RF-SW-MEDIA-HELM-026, RF-SW-MEDIA-HELM-027, RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
static void player_event(void *context, const RFMediaPlayerEvent *e)
{
  RFMediaSession *s = context;
  if (!s->view.entry || e->load_id != s->id) return;
  if (e->kind == RF_MEDIA_REMOTE) { rf_media_session_command(s, &e->command); return; }
  if (!s->loaded) return;
  if (e->serial && e->serial != s->pending) {
    if (e->kind == RF_MEDIA_FAILED) {
      for (size_t i = 0; i < sizeof s->presentation / sizeof *s->presentation; ++i) {
        if (s->presentation[i].serial != e->serial) continue;
        *presentation_flag(s, (RFMediaCommandKind)(RF_MEDIA_AUDIO_ONLY + i)) =
            s->presentation[i].previous;
        s->presentation[i].serial = 0;
        s->view.error = e->error < 0 ? e->error : RF_MEDIA_IO;
        publish(s);
        break;
      }
    }
    return;
  }
  if (s->interrupted && e->kind != RF_MEDIA_INTERRUPTION_ENDED && e->kind != RF_MEDIA_FAILED)
    return;
  if (!s->interrupted && e->kind == RF_MEDIA_INTERRUPTION_ENDED) return;
  RFMediaSessionView *v = &s->view;
  int seeking = s->pending && s->pending_kind == RF_MEDIA_SEEK;
  /* The browser can report a time update before acknowledging its seek. */
  if (v->podcast && seeking && e->kind == RF_MEDIA_POSITION && !e->serial) return;
  if (v->podcast && e->kind == RF_MEDIA_ENDED &&
      (!s->started || !s->wants_play || v->state != RF_MEDIA_PLAYING || s->seek_end || seeking)) return;
  RFMediaCommandKind acknowledged = e->serial ? s->pending_kind : RF_MEDIA_START;
  if (e->serial) s->pending = 0;
  if (!v->podcast || e->kind != RF_MEDIA_FAILED) sample(v, e);
  switch (e->kind) {
    case RF_MEDIA_READY:
      if (s->ready) break;
      s->ready = 1;
      v->state = RF_MEDIA_SESSION_PAUSED;
      if (v->podcast) {
        (void)rf_media_player_control(s->player, s->id, ++s->serial,
            &(RFMediaCommand){.kind = RF_MEDIA_AUDIO_ONLY, .enabled = 1});
        if (v->duration_ms > 0 && v->position_ms >= v->duration_ms) {
          s->seek_end = 1;
          s->wants_play = 0;
        }
      } else {
        if (v->audio_only) control(s, &(RFMediaCommand){.kind = RF_MEDIA_AUDIO_ONLY, .enabled = 1});
        if (v->fill) control(s, &(RFMediaCommand){.kind = RF_MEDIA_FILL, .enabled = 1});
        if (v->fullscreen) control(s, &(RFMediaCommand){.kind = RF_MEDIA_FULLSCREEN, .enabled = 1});
      }
      if (s->wants_play) request_play(s);
      break;
    case RF_MEDIA_STARTED:
      s->started = 1;
      v->state = RF_MEDIA_PLAYING;
      if (!s->played && e->position_ms >= 0) {
        s->played = 1;
        observe(s, RF_MEDIA_OBS_PLAYED);
      }
#if defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)
      reserve_local_successor(s);
#endif
      break;
    case RF_MEDIA_POSITION:
      if (!s->played && s->started && e->position_ms >= 0) {
        s->played = 1;
        /* A first known position from a podcast seek needs just one checkpoint. */
        if (!v->podcast || acknowledged != RF_MEDIA_SEEK) observe(s, RF_MEDIA_OBS_PLAYED);
      }
      if (acknowledged == RF_MEDIA_SEEK && e->position_ms >= 0) {
        if (v->podcast) {
          s->seek_end |= v->duration_ms > 0 && v->position_ms >= v->duration_ms;
          if (s->seek_end && s->wants_play) (void)play_pause(s, RF_MEDIA_PAUSE);
        }
        observe(s, RF_MEDIA_OBS_SEEK);
      } else if (v->state == RF_MEDIA_PLAYING && e->position_ms >= 0 && s->last_sample >= 0 &&
               v->position_ms >= s->last_sample && v->position_ms - s->last_sample >= TICK_MS) {
        observe(s, RF_MEDIA_OBS_TICK);
#if defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)
        reserve_local_successor(s);
#endif
      }
      break;
    case RF_MEDIA_PAUSED:
      v->state = RF_MEDIA_SESSION_PAUSED;
      if (!s->pending) s->wants_play = 0;
      observe(s, RF_MEDIA_OBS_PAUSE);
      break;
    case RF_MEDIA_INTERRUPTED:
      s->interrupted = 1;
      s->pending = 0;
      v->state = RF_MEDIA_SESSION_INTERRUPTED;
      observe(s, RF_MEDIA_OBS_INTERRUPT);
      break;
    case RF_MEDIA_INTERRUPTION_ENDED:
      s->interrupted = 0;
      v->state = RF_MEDIA_SESSION_PAUSED;
      if (e->may_resume && s->wants_play) request_play(s);
      else s->wants_play = 0;
      break;
    case RF_MEDIA_ENDED:
      if (!s->started) { fail(s, RF_MEDIA_IO); return; }
      finish_entry(s);
      break;
    case RF_MEDIA_FAILED:
      if (acknowledged == RF_MEDIA_PLAY && e->error == RF_MEDIA_DENIED) play_denied(s);
      else {
        if (!s->ready && !e->serial) preparation_failed(s, e->error);
        else fail(s, e->error);
        return;
      }
      break;
    default: return;
  }
  publish(s);
}
// @relation(RF-SW-MEDIA-HELM-023, RF-SW-MEDIA-HELM-026, RF-SW-MEDIA-HELM-027, RF-SW-HELM-POD-003, scope=range_end)

RFMediaResult rf_media_session_open(RFMediaSession **out, RFMediaObserveFn observe_fn, void *ctx)
{
  if (!out) return RF_MEDIA_INVALID;
  RFMediaSession *s = calloc(1, sizeof *s);
  if (!s) return RF_MEDIA_NOMEM;
  RFMediaResult r = rf_media_player_open(&s->player, player_event, s);
  if (r != RF_MEDIA_OK) { free(s); return r; }
  s->observe = observe_fn;
  s->context = ctx;
  s->view.position_ms = s->view.duration_ms = -1;
  s->view.rate = 1;
  *out = s;
  return RF_MEDIA_OK;
}

void rf_media_session_local_failure(RFMediaSession *s, RFMediaLocalFailureFn fn)
{
  if (s) s->local_failure = fn;
}

static RFMediaResult start_snapshot(RFMediaSession *s, const RFMediaEntry *entries,
    const RFPodcastSlot *episodes, size_t count, size_t start, int resume)
{
  int compact = episodes != NULL;
  size_t bytes = count * (compact ? sizeof *episodes : sizeof *entries);
  void *snapshot = malloc(bytes);
  if (!snapshot) return RF_MEDIA_NOMEM;
  memcpy(snapshot, compact ? (const void *)episodes : (const void *)entries, bytes);
  observe(s, RF_MEDIA_OBS_LEAVE);
  if (!flush_checkpoint(s)) { free(snapshot); return s->view.checkpoint_error; }
  s->advance = 0;
  unload(s);
  free(s->queue);
  free(s->episodes);
  s->queue = compact ? NULL : snapshot;
  s->episodes = compact ? snapshot : NULL;
  s->was_playing = 0;
  s->view = (RFMediaSessionView){.count=count};
  return select_entry(s, start, resume, 1);
}

RFMediaResult rf_media_session_start(RFMediaSession *s, const RFMediaEntry *entries,
    size_t count, size_t start, int resume)
{
  if (!s) return RF_MEDIA_INVALID;
  if (!count) return RF_MEDIA_EMPTY;
  if (!entries || start >= count || count > SIZE_MAX / sizeof *entries) return RF_MEDIA_INVALID;
  for (size_t i = 0; i < count; ++i)
    if (!valid(&entries[i]) || !strcmp(entries[i].label.item.scope, "podcast")) return RF_MEDIA_INVALID;
  return start_snapshot(s, entries, NULL, count, start, resume);
}

// @relation(RF-SW-HELM-POD-003, RF-SW-REC-POD-004, scope=range_start, role=Implementation)
void rf_media_session_podcast(RFMediaSession *s, const RFMediaPodcastOps *ops)
{
  if (s && !s->view.entry && ops) s->podcast = *ops;
}

RFMediaResult rf_media_session_podcast_start(RFMediaSession *s, const RFMediaEntry *entry)
{
  if (!s || !entry || !s->podcast.prepare || !s->podcast.pin ||
      !key(&entry->label.item, 1) || strcmp(entry->label.item.scope, "podcast")) return RF_MEDIA_INVALID;
  return start_snapshot(s, entry, NULL, 1, 0, 1);
}

RFMediaResult rf_media_session_podcast_list(RFMediaSession *s, const RFPodcastSlot *list,
    size_t count, size_t start)
{
  if (!s || !s->podcast.prepare || !s->podcast.lookup || !s->podcast.pin ||
      !list || start >= count || count > SIZE_MAX / sizeof *list) return RF_MEDIA_INVALID;
  for (size_t i = 0; i < count; ++i)
    if (!text(list[i].id, sizeof list[i].id, 1)) return RF_MEDIA_INVALID;
  return start_snapshot(s, NULL, list, count, start, 1);
}

void rf_media_session_update(RFMediaSession *s)
{
  if (!s) return;
  int admitted = flush_checkpoint(s);
  if (s->advance && admitted) {
    s->advance = 0;
    (void)select_entry(s, s->view.index + 1, 1, 1);
  } else if (s->pinned && !s->loaded && s->view.state == RF_MEDIA_LOADING) {
    (void)prepare_podcast(s, 0);
  }
}
// @relation(RF-SW-HELM-POD-003, RF-SW-REC-POD-004, scope=range_end)

void rf_media_session_view(const RFMediaSession *s, RFMediaSessionView *out)
{
  *out = s->view;
  if (out->error == RF_MEDIA_OK) out->error = out->podcast ? out->checkpoint_error : s->admission;
}

// @relation(RF-SW-MEDIA-HELM-019, scope=range_start, role=Implementation)
void rf_media_session_surface(RFMediaSession *s, const RFMediaSurface *surface)
{
  rf_media_player_surface(s->player, surface);
}

void rf_media_session_foreground(RFMediaSession *s, int foreground)
{
  if (!foreground && s->view.podcast) observe(s, RF_MEDIA_OBS_LEAVE);
  rf_media_player_foreground(s->player, foreground);
}
// @relation(RF-SW-MEDIA-HELM-019, scope=range_end)

void rf_media_session_close(RFMediaSession *s)
{
  if (!s) return;
  stop(s);
  rf_media_player_close(s->player);
  free(s);
}
