#include "media_session.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

struct RFMediaPlayer {
  RFMediaPlayerEventFn fn;
  void *ctx;
  uint64_t id, serial;
  RFMediaCommand cmd;
  RFMediaNow now;
  int64_t start;
  int loads, foreground, visible, wakes;
};
static RFMediaPlayer fake;
static RFMediaObservation observations[64];
static size_t observed;
static RFMediaResult admission;

RFMediaResult rf_media_player_open(RFMediaPlayer **out, RFMediaPlayerEventFn fn, void *ctx)
{
  fake = (RFMediaPlayer){.fn = fn, .ctx = ctx};
  *out = &fake;
  return RF_MEDIA_OK;
}
RFMediaResult rf_media_player_load(RFMediaPlayer *p, uint64_t id,
    const RFMediaCopy *copy, int64_t start)
{
  assert(!p->id && copy->item.id[0]);
  p->id = id;
  p->start = start;
  ++p->loads;
  return RF_MEDIA_OK;
}
RFMediaResult rf_media_player_control(RFMediaPlayer *p, uint64_t id,
    uint64_t serial, const RFMediaCommand *cmd)
{
  assert(id == p->id && serial);
  p->cmd = *cmd;
  p->serial = serial;
  return RF_MEDIA_OK;
}
void rf_media_player_surface(RFMediaPlayer *p, const RFMediaSurface *s) { p->visible = s->visible; }
void rf_media_player_now(RFMediaPlayer *p, const RFMediaNow *n) { p->now = n ? *n : (RFMediaNow){0}; }
void rf_media_player_foreground(RFMediaPlayer *p, int fg) { p->foreground = fg; }
void rf_media_player_unload(RFMediaPlayer *p, uint64_t id) { assert(p->id == id); p->id = 0; }
void rf_media_player_close(RFMediaPlayer *p) { assert(!p->id); p->fn = NULL; }

static void note_player_wake(void *ctx)
{
  assert(ctx == &fake);
  ++fake.wakes;
}

static RFMediaResult observe(void *ctx, const RFMediaObservation *o)
{
  assert(ctx == &fake && observed < sizeof observations / sizeof *observations);
  observations[observed++] = *o;
  return admission;
}
static RFMediaEntry entry(const char *id, const char *occ, int64_t duration, int64_t resume)
{
  RFMediaEntry e = {.duration_ms = duration, .bookmark_ms = resume};
  e.label.item = (RFMediaKey){"rec", ""};
  strcpy(e.label.item.id, id);
  e.copy.item = e.label.item;
  e.copy.representation = (RFMediaKey){"rec", "representation"};
  strcpy(e.copy.revision, "revision");
  strcpy(e.copy.mime, "video/mp4");
  e.copy.bytes = 12;
  if (*occ) {
    strcpy(e.occurrence.scope, "rec");
    strcpy(e.occurrence.id, occ);
  }
  strcpy(e.viewing_basis, "2:3");
  return e;
}
static RFMediaSessionView view(RFMediaSession *s)
{
  RFMediaSessionView v = {0};
  rf_media_session_view(s, &v);
  return v;
}
static RFMediaResult command(RFMediaSession *s, RFMediaCommandKind kind)
{
  return rf_media_session_command(s, &(RFMediaCommand){.kind = kind, .enabled = 1});
}
static void event(RFMediaEventKind kind, uint64_t id, uint64_t serial,
    int64_t pos, int64_t duration, int resume)
{
  fake.fn(fake.ctx, &(RFMediaPlayerEvent){.kind = kind, .load_id = id, .serial = serial,
      .position_ms = pos, .duration_ms = duration, .rate = 1,
      .may_resume = resume, .error = RF_MEDIA_MISSING});
}
static void ready(int64_t pos, int64_t duration)
{
  event(RF_MEDIA_READY, fake.id, 0, pos, duration, 0);
}
static void started(int64_t pos, int64_t duration)
{
  event(RF_MEDIA_STARTED, fake.id, fake.serial, pos, duration, 0);
}

// @relation(RF-SWT-MEDIA-HELM-016, RF-SWT-MEDIA-HELM-018, RF-SWT-MEDIA-HELM-019, RF-SWT-MEDIA-HELM-021, RF-SWT-MEDIA-HELM-022, RF-SWT-MEDIA-HELM-023, RF-SWT-MEDIA-HELM-027, scope=line, role=Test)
static void immutable_queue_advances_only_on_end(void)
{
  RFMediaSession *s = NULL;
  observed = 0;
  assert(rf_media_session_open(&s, observe, &fake) == RF_MEDIA_OK);
  RFMediaEntry q[] = {entry("repeat", "one", 480001, 96000),
                      entry("repeat", "two", 480000, 96000)};
  assert(rf_media_session_start(s, q, 2, 0, 1) == RF_MEDIA_OK);
  assert(view(s).state == RF_MEDIA_LOADING && fake.loads == 1 && fake.start == 96000);
  assert(!view(s).recent_until);
  assert(rf_media_session_start(s, NULL, 0, 0, 0) == RF_MEDIA_EMPTY);
  memset(q, 0, sizeof q);
  uint64_t old = fake.id;
  ready(96000, 480001);
  assert(fake.cmd.kind == RF_MEDIA_PLAY && !observed);
  started(96000, 480001);
  assert(observed == 1 && observations[0].kind == RF_MEDIA_OBS_PLAYED);
  assert(!strcmp(observations[0].basis, "2:3"));
  assert(observations[0].bookmark == RF_MEDIA_BOOKMARK_SET);
  assert(view(s).state == RF_MEDIA_PLAYING);
  rf_media_session_surface(s, &(RFMediaSurface){.w = 1, .h = 1, .visible = 1});
  assert(fake.visible);
  assert(command(s, RF_MEDIA_AUDIO_ONLY) == RF_MEDIA_OK);
  assert(view(s).audio_only && view(s).position_ms == 96000 && fake.id == old);
  rf_media_session_foreground(s, 0);
  assert(!fake.foreground && fake.id == old);
  event(RF_MEDIA_ENDED, old, 0, 480001, 480001, 0);
  assert(observations[1].kind == RF_MEDIA_OBS_COMPLETE &&
         observations[1].bookmark == RF_MEDIA_BOOKMARK_CLEAR);
  assert(fake.loads == 2 && fake.start == 0 && view(s).index == 1 &&
         !strcmp(view(s).entry->occurrence.id, "two"));
  event(RF_MEDIA_FAILED, old, 0, 0, -1, 0);
  assert(view(s).state == RF_MEDIA_LOADING);
  event(RF_MEDIA_FAILED, fake.id, 0, -1, -1, 0);
  assert(view(s).state == RF_MEDIA_SESSION_FAILED && view(s).index == 1 && observed == 2);
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK && fake.loads == 3);
  ready(0, 480000);
  started(0, 480000);
  event(RF_MEDIA_ENDED, fake.id, 0, 480000, 480000, 0);
  assert(view(s).state == RF_MEDIA_SESSION_COMPLETE && view(s).index == 1);
  assert(view(s).recent_until > 0);
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK && fake.start == 0);
  assert(command(s, RF_MEDIA_STOP) == RF_MEDIA_OK && !fake.now.load_id && !view(s).entry);
  assert(!view(s).recent_until);
  rf_media_session_close(s);
  assert(!fake.fn);
}

// @relation(RF-SWT-MEDIA-HELM-017, RF-SWT-MEDIA-HELM-025, RF-SWT-MEDIA-HELM-026, RF-SWT-MEDIA-HELM-027, scope=line, role=Test)
static void confirmed_transport_and_interruptions(void)
{
  RFMediaSession *s = NULL;
  observed = 0;
  RFMediaEntry q = entry("video", "", 480000, 60000);
  assert(rf_media_session_open(&s, observe, &fake) == RF_MEDIA_OK);
  rf_media_session_wake(s, note_player_wake);
  assert(rf_media_session_start(s, &q, 1, 0, 1) == RF_MEDIA_OK && fake.start == 0);
  ready(0, 480000);
  started(5000, 480000);
  assert(!view(s).can_prev && command(s, RF_MEDIA_PREV) == RF_MEDIA_EMPTY);
  event(RF_MEDIA_POSITION, fake.id, 0, 5001, 480000, 0);
  assert(command(s, RF_MEDIA_PREV) == RF_MEDIA_OK && fake.cmd.position_ms == 0);
  uint64_t seek = fake.serial;
  assert(view(s).position_ms == 5001);
  int wakes = fake.wakes;
  assert(command(s, RF_MEDIA_PAUSE) == RF_MEDIA_OK);
  assert(view(s).state == RF_MEDIA_PLAYING && fake.wakes == wakes);
  event(RF_MEDIA_POSITION, fake.id, seek, 0, 480000, 0);
  assert(view(s).position_ms == 5001 && fake.wakes == wakes);
  event(RF_MEDIA_PAUSED, fake.id, fake.serial, 5001, 480000, 0);
  assert(view(s).state == RF_MEDIA_SESSION_PAUSED && !fake.now.playing);
  assert(fake.wakes == wakes + 1);
  event(RF_MEDIA_REMOTE, fake.id + 1, 0, 0, 0, 0);
  assert(view(s).state == RF_MEDIA_SESSION_PAUSED && fake.wakes == wakes + 1);
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK);
  started(5001, 480000);
  event(RF_MEDIA_INTERRUPTED, fake.id, 0, 6000, 480000, 0);
  assert(view(s).state == RF_MEDIA_SESSION_INTERRUPTED && view(s).position_ms == 6000);
  assert(command(s, RF_MEDIA_PAUSE) == RF_MEDIA_OK);
  uint64_t serial = fake.serial;
  event(RF_MEDIA_INTERRUPTION_ENDED, fake.id, 0, -1, -1, 1);
  assert(fake.serial == serial && view(s).state == RF_MEDIA_SESSION_PAUSED);
  admission = RF_MEDIA_BUSY;
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK);
  started(6000, 480000);
  event(RF_MEDIA_INTERRUPTED, fake.id, 0, 7000, 480000, 0);
  assert(view(s).error == RF_MEDIA_BUSY);
  event(RF_MEDIA_INTERRUPTION_ENDED, fake.id, 0, -1, -1, 0);
  assert(fake.serial != serial && view(s).state == RF_MEDIA_SESSION_PAUSED);
  admission = RF_MEDIA_OK;
  rf_media_session_close(s);
}

// @relation(RF-SWT-MEDIA-HELM-017, RF-SWT-MEDIA-HELM-027, scope=line, role=Test)
static void resume_boundaries_and_long_remote_seek(void)
{
  RFMediaSession *s = NULL;
  observed = 0;
  assert(rf_media_session_open(&s, observe, &fake) == RF_MEDIA_OK);
  RFMediaEntry q = entry("video", "", 500000, 50000);
  const int64_t points[] = {50000, 50001, 449999, 450000};
  const int64_t expected[] = {0, 50001, 449999, 0};
  for (size_t i = 0; i < sizeof points / sizeof *points; ++i) {
    q.bookmark_ms = points[i];
    assert(rf_media_session_start(s, &q, 1, 0, 1) == RF_MEDIA_OK &&
           fake.start == expected[i]);
  }
  ready(0, 500000);
  started(490000, 500000);
  fake.fn(fake.ctx, &(RFMediaPlayerEvent){.kind = RF_MEDIA_REMOTE, .load_id = fake.id,
      .command = {.kind = RF_MEDIA_NEXT}});
  assert(fake.cmd.kind == RF_MEDIA_SEEK && fake.cmd.position_ms == 500000);
  event(RF_MEDIA_POSITION, fake.id, fake.serial, 500000, 500000, 0);
  assert(observations[observed - 1].kind == RF_MEDIA_OBS_SEEK &&
         observations[observed - 1].bookmark == RF_MEDIA_BOOKMARK_CLEAR);
  rf_media_session_close(s);
}

// @relation(RF-SWT-MEDIA-HELM-016, RF-SWT-MEDIA-HELM-023, scope=line, role=Test)
static void denied_play_can_retry_without_repreparing(void)
{
  RFMediaSession *s = NULL;
  observed = 0;
  RFMediaEntry q = entry("video", "", 500000, 0);
  assert(rf_media_session_open(&s, observe, &fake) == RF_MEDIA_OK);
  assert(rf_media_session_start(s, &q, 1, 0, 0) == RF_MEDIA_OK);
  ready(0, 500000);
  uint64_t id = fake.id;
  fake.fn(fake.ctx, &(RFMediaPlayerEvent){.kind = RF_MEDIA_FAILED, .load_id = id,
      .serial = fake.serial, .error = RF_MEDIA_DENIED, .position_ms = 0, .duration_ms = 500000});
  assert(view(s).error == RF_MEDIA_DENIED && !observed && fake.now.can_play);
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK && fake.id == id && fake.loads == 1);
  started(0, 500000);
  assert(command(s, RF_MEDIA_FULLSCREEN) == RF_MEDIA_OK && view(s).fullscreen);
  fake.fn(fake.ctx, &(RFMediaPlayerEvent){.kind = RF_MEDIA_FAILED, .load_id = id,
      .serial = fake.serial, .error = RF_MEDIA_DENIED, .position_ms = 1, .duration_ms = 500000});
  assert(!view(s).fullscreen && view(s).state == RF_MEDIA_PLAYING && fake.id == id);
  rf_media_session_close(s);
}

// @relation(RF-SWT-MEDIA-HELM-017, RF-SWT-MEDIA-HELM-027, scope=line, role=Test)
static void projected_duration_is_not_an_engine_confirmation(void)
{
  RFMediaSession *s = NULL;
  observed = 0;
  RFMediaEntry q[] = {entry("a", "one", 500000, 100000), entry("b", "two", -1, 0)};
  assert(rf_media_session_open(&s, observe, &fake) == RF_MEDIA_OK);
  assert(rf_media_session_start(s, q, 2, 0, 1) == RF_MEDIA_OK && fake.start == 100000);
  ready(100000, -1);
  started(100000, -1);
  assert(view(s).duration_ms == -1 && !view(s).can_seek && view(s).can_next);
  assert(observations[0].bookmark == RF_MEDIA_BOOKMARK_KEEP);
  assert(command(s, RF_MEDIA_NEXT) == RF_MEDIA_OK && view(s).index == 1);
  assert(observations[1].kind == RF_MEDIA_OBS_LEAVE && observations[1].play_id == observations[0].play_id);
  rf_media_session_close(s);
}

// @relation(RF-SWT-HELM-POD-001, scope=range_start, role=Test)
static RFMediaEntry episode(const char *id, int64_t duration, int64_t resume)
{
  RFMediaEntry e = entry(id, "", duration, resume);
  strcpy(e.label.item.scope, "podcast");
  e.copy = (RFMediaCopy){0}; /* Playback is admitted by the cache, not metadata. */
  return e;
}

static struct {
  char pin[RF_MEDIA_ID_CAP];
  RFMediaResult copy_result;
  int requests, selected;
} podcast;

static RFMediaResult podcast_prepare(void *ctx, const RFMediaEntry *e, RFMediaCopy *out, int request)
{
  assert(ctx == &fake && !strcmp(podcast.pin, e->label.item.id));
  podcast.requests += request;
  if (podcast.copy_result == RF_MEDIA_OK) {
    *out = entry(e->label.item.id, "", 0, 0).copy;
    out->item = e->label.item;
    strcpy(out->mime, "audio/mpeg");
  }
  return podcast.copy_result;
}

static RFMediaResult podcast_lookup(void *ctx, const char *id, RFMediaEntry *out)
{
  assert(ctx == &fake && *id);
  *out = episode(id, !strcmp(id, "first") ? 600000 : 9000, 0);
  if (!strcmp(id, "next")) ++podcast.selected;
  return RF_MEDIA_OK;
}

static void podcast_pin(void *ctx, const char *id)
{
  assert(ctx == &fake);
  strcpy(podcast.pin, id);
}

static RFMediaSession *open_podcast(void)
{
  RFMediaSession *s = NULL;
  memset(&podcast, 0, sizeof podcast);
  observed = 0;
  assert(rf_media_session_open(&s, observe, &fake) == RF_MEDIA_OK);
  rf_media_session_podcast(s, &(RFMediaPodcastOps){podcast_prepare, podcast_lookup, podcast_pin});
  return s;
}

static void duration_policy_for_all_media(void)
{
  for (int pod=0; pod<2; ++pod) {
    for (int length=479999; length<=480001; ++length) {
      RFMediaSession *s=open_podcast();
      RFMediaEntry e=pod ? episode("boundary",length,100000) : entry("boundary","",length,100000);
      assert((pod ? rf_media_session_podcast_start(s,&e) : rf_media_session_start(s,&e,1,0,1))==RF_MEDIA_OK);
      int long_item=length>480000;
      assert(fake.start==(long_item ? 100000 : 0));
      ready(fake.start,length); started(fake.start,length);
      assert(view(s).can_next==long_item && view(s).can_prev==long_item);
      assert(observations[0].bookmark==(long_item ? RF_MEDIA_BOOKMARK_SET : RF_MEDIA_BOOKMARK_CLEAR));
      if (long_item) {
        assert(command(s,RF_MEDIA_PREV)==RF_MEDIA_OK && fake.cmd.position_ms==70000);
        event(RF_MEDIA_POSITION,fake.id,fake.serial,70000,length,0);
        assert(command(s,RF_MEDIA_NEXT)==RF_MEDIA_OK && fake.cmd.position_ms==130000);
      } else assert(command(s,RF_MEDIA_NEXT)==RF_MEDIA_EMPTY);
      rf_media_session_close(s);
    }
  }
}

static void podcast_checkpoints_short_items_and_clamps_controls(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("brief", 12000, 3000);
  podcast.copy_result = RF_MEDIA_PENDING;
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  assert(view(s).state == RF_MEDIA_LOADING && !fake.loads && podcast.requests == 1 && !observed);
  rf_media_session_update(s);
  assert(!fake.loads && podcast.requests == 1);
  podcast.copy_result = RF_MEDIA_OK;
  rf_media_session_update(s);
  assert(fake.start == 0 && fake.loads == 1);
  ready(0, 12000);
  assert(!observed);
  started(0, 12000);
  assert(observations[0].kind == RF_MEDIA_OBS_PLAYED && observations[0].bookmark == RF_MEDIA_BOOKMARK_CLEAR);
  event(RF_MEDIA_POSITION, fake.id, 0, 8500, 12000, 0);
  assert(observations[1].kind == RF_MEDIA_OBS_TICK && observations[1].position_ms == 8500);
  fake.fn(fake.ctx, &(RFMediaPlayerEvent){.kind = RF_MEDIA_REMOTE, .load_id = fake.id,
      .command = {.kind = RF_MEDIA_PREV}});
  assert(fake.cmd.kind == RF_MEDIA_SEEK && fake.cmd.position_ms == 0);
  event(RF_MEDIA_POSITION, fake.id, fake.serial, 0, 12000, 0);
  assert(observations[2].kind == RF_MEDIA_OBS_SEEK && observations[2].position_ms == 0);
  assert(command(s, RF_MEDIA_NEXT) == RF_MEDIA_EMPTY);
  assert(rf_media_session_command(s,&(RFMediaCommand){.kind=RF_MEDIA_SEEK,.position_ms=12000})==RF_MEDIA_OK);
  event(RF_MEDIA_POSITION, fake.id, fake.serial, 11999, 12000, 0); /* Engine rounding. */
  event(RF_MEDIA_ENDED, fake.id, 0, 12000, 12000, 0); /* Scrub/skip, not a natural end. */
  assert(view(s).state != RF_MEDIA_SESSION_COMPLETE && !podcast.selected);
  for (size_t i = 0; i < observed; ++i) assert(observations[i].kind != RF_MEDIA_OBS_COMPLETE);
  if (fake.cmd.kind == RF_MEDIA_PAUSE)
    event(RF_MEDIA_PAUSED, fake.id, fake.serial, 12000, 12000, 0);
  const double speeds[] = {0.49, 0.5, 1., 3., 3.01};
  for (size_t i = 0; i < sizeof speeds / sizeof *speeds; ++i) {
    double speed = speeds[i];
    RFMediaResult r = rf_media_session_command(s, &(RFMediaCommand){.kind = RF_MEDIA_RATE, .rate = speed});
    assert(r == (speed < .5 || speed > 3. ? RF_MEDIA_INVALID : RF_MEDIA_OK));
    if (r == RF_MEDIA_OK) {
      fake.fn(fake.ctx, &(RFMediaPlayerEvent){.kind = RF_MEDIA_POSITION, .load_id = fake.id,
          .serial = fake.serial, .position_ms = 12000, .duration_ms = 12000, .rate = speed});
      assert(view(s).rate == speed);
    }
  }
  size_t saved = observed;
  assert(command(s, RF_MEDIA_STOP) == RF_MEDIA_OK && !*podcast.pin);
  assert(observed == saved);
  rf_media_session_close(s);
}

static void podcast_paused_checkpoint_is_not_replayed_on_exit(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("paused", 90000, 12000);
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  ready(12000, 90000);
  started(12000, 90000);
  assert(command(s, RF_MEDIA_PAUSE) == RF_MEDIA_OK);
  admission = RF_MEDIA_PENDING; /* Already accepted for delivery. */
  event(RF_MEDIA_PAUSED, fake.id, fake.serial, 13000, 90000, 0);
  admission = RF_MEDIA_OK;
  assert(observed == 2 && observations[1].kind == RF_MEDIA_OBS_PAUSE &&
         observations[1].position_ms == 13000);

  /* The other device may have advanced or completed the episode since Pause. */
  rf_media_session_foreground(s, 0);
  assert(observed == 2);
  rf_media_session_close(s);
  assert(observed == 2);
}

static void podcast_saves_new_progress_on_background_and_stop(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("progress", 90000, 12000);
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  ready(12000, 90000);
  started(12000, 90000);
  event(RF_MEDIA_POSITION, fake.id, 0, 13000, 90000, 0);
  rf_media_session_foreground(s, 0);
  assert(observed == 2 && observations[1].kind == RF_MEDIA_OBS_LEAVE &&
         observations[1].position_ms == 13000);
  event(RF_MEDIA_POSITION, fake.id, 0, 14000, 90000, 0);
  assert(command(s, RF_MEDIA_STOP) == RF_MEDIA_OK);
  assert(observed == 3 && observations[2].kind == RF_MEDIA_OBS_STOP &&
         observations[2].position_ms == 14000);
  rf_media_session_close(s);
}

static void podcast_lifecycle_retries_the_same_unadmitted_checkpoint(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("offline", 90000, 12000);
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  ready(12000, 90000);
  started(12000, 90000);
  assert(command(s, RF_MEDIA_PAUSE) == RF_MEDIA_OK);
  admission = RF_MEDIA_BUSY;
  event(RF_MEDIA_PAUSED, fake.id, fake.serial, 13000, 90000, 0);
  assert(observed == 2 && view(s).checkpoint_error == RF_MEDIA_BUSY);
  RFMediaObservation paused = observations[1];

  admission = RF_MEDIA_OK;
  assert(command(s, RF_MEDIA_STOP) == RF_MEDIA_OK);
  assert(observed == 3 && view(s).checkpoint_error == RF_MEDIA_OK &&
         observations[2].kind == RF_MEDIA_OBS_PAUSE && observations[2].position_ms == 13000 &&
         observations[2].play_id == paused.play_id && observations[2].sequence == paused.sequence &&
         observations[2].observed_unix_ms == paused.observed_unix_ms);
  rf_media_session_close(s);
  assert(observed == 3);
}

static void podcast_checkpoints_real_seeks_but_not_unchanged_samples(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("seek", 90000, 12000);
  RFMediaCommand seek = {.kind = RF_MEDIA_SEEK, .position_ms = 12000};
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  ready(12000, 90000);
  started(12000, 90000);
  assert(rf_media_session_command(s, &seek) == RF_MEDIA_OK);
  event(RF_MEDIA_POSITION, fake.id, fake.serial, 12000, 90000, 0);
  assert(observed == 1); /* No movement and no new progress. */

  event(RF_MEDIA_POSITION, fake.id, 0, 13000, 90000, 0);
  assert(rf_media_session_command(s, &seek) == RF_MEDIA_OK);
  event(RF_MEDIA_POSITION, fake.id, 0, 12000, 90000, 0); /* Time update before seek ACK. */
  event(RF_MEDIA_POSITION, fake.id, fake.serial, 12000, 90000, 0);
  assert(observed == 2 && observations[1].kind == RF_MEDIA_OBS_SEEK &&
         observations[1].position_ms == 12000);
  assert(command(s, RF_MEDIA_PAUSE) == RF_MEDIA_OK);
  event(RF_MEDIA_PAUSED, fake.id, fake.serial, 12000, 90000, 0);
  assert(observed == 2);
  rf_media_session_close(s);
  assert(observed == 2);
}

static void podcast_waits_for_the_seek_ack_before_saving_the_target(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("seek-pending", 90000, 12000);
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  ready(12000, 90000);
  started(12000, 90000);
  assert(rf_media_session_command(s,&(RFMediaCommand){.kind=RF_MEDIA_SEEK,.position_ms=42000})==RF_MEDIA_OK);
  event(RF_MEDIA_POSITION, fake.id, 0, 42000, 90000, 0);
  rf_media_session_foreground(s, 0);
  assert(observed == 1);
  event(RF_MEDIA_POSITION, fake.id, fake.serial, 42000, 90000, 0);
  assert(observed == 2 && observations[1].kind == RF_MEDIA_OBS_SEEK &&
         observations[1].position_ms == 42000);
  rf_media_session_close(s);
  assert(observed == 2);
}

static void podcast_first_known_position_can_be_an_acknowledged_seek(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("seek-first", 90000, 12000);
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  ready(12000, 90000);
  started(-1, 90000);
  assert(!observed);
  assert(command(s, RF_MEDIA_PREV) == RF_MEDIA_OK);
  event(RF_MEDIA_POSITION, fake.id, fake.serial, 0, 90000, 0);
  assert(observed == 1 && observations[0].kind == RF_MEDIA_OBS_SEEK &&
         observations[0].position_ms == 0);
  rf_media_session_close(s);
}

static void podcast_needs_a_selection_and_confirmed_playback(void)
{
  RFMediaSession *s = open_podcast();
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_EMPTY && !fake.loads && !observed);
  RFMediaEntry e = episode("not-played", 90000, 12000);
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  ready(12000, 90000);
  uint64_t play = fake.serial;
  assert(command(s, RF_MEDIA_PAUSE) == RF_MEDIA_OK);
  event(RF_MEDIA_STARTED, fake.id, play, 12000, 90000, 0); /* Superseded by Pause. */
  event(RF_MEDIA_PAUSED, fake.id, fake.serial, 12000, 90000, 0);
  rf_media_session_foreground(s, 0);
  assert(!observed);
  rf_media_session_close(s);
  assert(!observed);
}

static void podcast_waits_for_durable_completion_before_advancing(void)
{
  RFMediaSession *s = open_podcast();
  RFPodcastSlot list[] = {{"prior", 0}, {"first", 0}, {"next", 2000}};
  assert(rf_media_session_podcast_list(s, list, 3, 1) == RF_MEDIA_OK);
  assert(view(s).index == 1 && view(s).count == 3 && podcast.requests == 1);
  strcpy(list[2].id, "reordered"); /* A later library edit cannot redirect playback. */
  ready(0, 7000);
  started(0, 7000);
  uint64_t old = fake.id;
  assert(command(s, RF_MEDIA_PAUSE) == RF_MEDIA_OK);
  event(RF_MEDIA_PAUSED, old, fake.serial, 6999, 7000, 0);
  assert(observations[observed-1].kind == RF_MEDIA_OBS_PAUSE);
  event(RF_MEDIA_ENDED, old, 0, 7000, 7000, 0); /* A paused transport cannot finish. */
  assert(!podcast.selected && view(s).state == RF_MEDIA_SESSION_PAUSED);
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK);
  started(6999, 7000);
  admission = RF_MEDIA_BUSY;
  event(RF_MEDIA_ENDED, old, 0, 7000, 7000, 0);
  assert(observations[observed-1].kind == RF_MEDIA_OBS_COMPLETE);
  RFMediaObservation complete = observations[observed-1];
  rf_media_session_update(s);
  assert(fake.loads == 1 && view(s).error == RF_MEDIA_BUSY);
  admission = RF_MEDIA_OK;
  podcast.copy_result = RF_MEDIA_MISSING;
  rf_media_session_update(s);
  assert(podcast.selected == 1 && observations[observed-1].sequence == complete.sequence);
  assert(view(s).state == RF_MEDIA_SESSION_FAILED && !strcmp(view(s).entry->label.item.id, "next"));
  assert(!*podcast.pin && fake.loads == 1);
  size_t accepted = observed;
  event(RF_MEDIA_ENDED, old, 0, 7000, 7000, 0); /* Late/repeated notification. */
  assert(observed == accepted);
  podcast.copy_result = RF_MEDIA_OK;
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK && fake.loads == 2 && fake.start == 0);
  ready(0, 9000);
  started(0, 9000);
  event(RF_MEDIA_ENDED, fake.id, 0, 9000, 9000, 0);
  rf_media_session_update(s);
  assert(view(s).state == RF_MEDIA_SESSION_COMPLETE && !*podcast.pin && fake.loads == 2);
  rf_media_session_close(s);
}
static void local_queue_navigation(void)
{
  RFMediaSession *s = open_podcast();
  RFPodcastSlot list[] = {{"prior", 123}, {"first", 0}, {"next", 0}};
  assert(rf_media_session_podcast_list(s, list, 3, 1) == RF_MEDIA_OK);
  ready(0, 9000); started(0, 9000);
  assert(command(s, RF_MEDIA_PAUSE) == RF_MEDIA_OK);
  event(RF_MEDIA_PAUSED, fake.id, fake.serial, 456, 9000, 0);
  RFMediaSessionView paused = view(s);
  assert(paused.can_prev && paused.can_next);
  assert(command(s, RF_MEDIA_PREV) == RF_MEDIA_OK && fake.start == 0);
  ready(0, 9000);
  assert(view(s).index == 0 && view(s).state == RF_MEDIA_SESSION_PAUSED);
  assert(command(s, RF_MEDIA_PREV) == RF_MEDIA_EMPTY);
  assert(command(s, RF_MEDIA_NEXT) == RF_MEDIA_OK && fake.start == 0);
  assert(view(s).index == 1 && !podcast.selected);
  rf_media_session_close(s);
}
static void podcast_failure_does_not_complete_or_advance(void)
{
  RFMediaSession *s = open_podcast();
  RFPodcastSlot list[] = {{"first", 145000}, {"next", 2000}};
  assert(rf_media_session_podcast_list(s, list, 2, 0) == RF_MEDIA_OK);
  ready(145000, 600000);
  event(RF_MEDIA_FAILED, fake.id, fake.serial, 600000, 600000, 0);
  rf_media_session_update(s);
  assert(!observed && !podcast.selected && !*podcast.pin);
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK && fake.start == 145000);
  ready(145000, 600000);
  started(145000, 600000);
  assert(command(s, RF_MEDIA_PREV) == RF_MEDIA_OK && fake.cmd.position_ms == 115000);
  event(RF_MEDIA_POSITION, fake.id, fake.serial, 115000, 600000, 0);
  assert(command(s, RF_MEDIA_NEXT) == RF_MEDIA_OK && fake.cmd.position_ms == 175000);
  event(RF_MEDIA_POSITION, fake.id, fake.serial, 175000, 600000, 0);
  event(RF_MEDIA_POSITION, fake.id, 0, 176000, 600000, 0);
  event(RF_MEDIA_FAILED, fake.id, 0, 600000, 600000, 0);
  assert(view(s).state == RF_MEDIA_SESSION_FAILED && !podcast.selected);
  assert(observations[observed-1].kind == RF_MEDIA_OBS_LEAVE && observations[observed-1].position_ms == 176000);
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK && fake.start == 176000);
  rf_media_session_close(s);
}

static void lost_podcast_copy(void *ctx, const RFMediaCopy *copy, RFMediaResult reason)
{
  assert(ctx == &fake && reason == RF_MEDIA_MISSING);
  assert(!strcmp(copy->item.scope, "podcast") && !strcmp(copy->item.id, "missing-copy"));
  assert(!strcmp(copy->revision, "revision") && copy->bytes == 12);
  podcast.copy_result = RF_MEDIA_PENDING;
}

static void podcast_retry_rechecks_a_missing_local_copy(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("missing-copy", 9000, 400);
  rf_media_session_local_failure(s, lost_podcast_copy);
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  event(RF_MEDIA_FAILED, fake.id, 0, -1, -1, 0);
  assert(view(s).state == RF_MEDIA_SESSION_FAILED && !observed);
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK && view(s).state == RF_MEDIA_LOADING);
  assert(fake.loads == 1); /* The retry waits for new bytes, not the missing copy. */
  podcast.copy_result = RF_MEDIA_OK;
  rf_media_session_update(s);
  assert(fake.loads == 2 && fake.start == 0);
  rf_media_session_close(s);
}

static void podcast_natural_end_without_a_progress_sample(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("tiny", 20, 0);
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK);
  ready(0, 20);
  started(-1, 20);
  assert(!observed);
  event(RF_MEDIA_ENDED, fake.id, 0, 20, 20, 0);
  rf_media_session_update(s);
  assert(observed == 1 && observations[0].kind == RF_MEDIA_OBS_COMPLETE);
  assert(view(s).state == RF_MEDIA_SESSION_COMPLETE && fake.loads == 1);
  rf_media_session_close(s);
}
static void podcast_ignores_stale_end_bookmark(void)
{
  RFMediaSession *s = open_podcast();
  RFMediaEntry e = episode("end-seek", 1000, 1000);
  assert(rf_media_session_podcast_start(s, &e) == RF_MEDIA_OK && fake.start == 0);
  ready(0, 1000);
  assert(fake.cmd.kind == RF_MEDIA_PLAY && !observed);
  rf_media_session_close(s);
}
// @relation(RF-SWT-HELM-POD-001, scope=range_end)

int main(void)
{
  podcast_paused_checkpoint_is_not_replayed_on_exit();
  podcast_saves_new_progress_on_background_and_stop();
  podcast_lifecycle_retries_the_same_unadmitted_checkpoint();
  podcast_checkpoints_real_seeks_but_not_unchanged_samples();
  podcast_waits_for_the_seek_ack_before_saving_the_target();
  podcast_first_known_position_can_be_an_acknowledged_seek();
  podcast_needs_a_selection_and_confirmed_playback();
  podcast_checkpoints_short_items_and_clamps_controls();
  local_queue_navigation();
  podcast_waits_for_durable_completion_before_advancing();
  podcast_failure_does_not_complete_or_advance();
  podcast_retry_rechecks_a_missing_local_copy();
  podcast_natural_end_without_a_progress_sample();
  podcast_ignores_stale_end_bookmark();
  duration_policy_for_all_media();
  projected_duration_is_not_an_engine_confirmation();
  denied_play_can_retry_without_repreparing();
  immutable_queue_advances_only_on_end();
  confirmed_transport_and_interruptions();
  resume_boundaries_and_long_remote_seek();
}
