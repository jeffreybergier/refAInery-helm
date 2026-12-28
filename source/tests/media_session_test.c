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
  int loads, foreground, visible;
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
  assert(command(s, RF_MEDIA_PLAY) == RF_MEDIA_OK && fake.start == 0);
  assert(command(s, RF_MEDIA_STOP) == RF_MEDIA_OK && !fake.now.load_id && !view(s).entry);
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
  assert(rf_media_session_start(s, &q, 1, 0, 1) == RF_MEDIA_OK && fake.start == 0);
  ready(0, 480000);
  started(5000, 480000);
  assert(!view(s).can_prev && command(s, RF_MEDIA_PREV) == RF_MEDIA_EMPTY);
  event(RF_MEDIA_POSITION, fake.id, 0, 5001, 480000, 0);
  assert(command(s, RF_MEDIA_PREV) == RF_MEDIA_OK && fake.cmd.position_ms == 0);
  uint64_t seek = fake.serial;
  assert(view(s).position_ms == 5001);
  assert(command(s, RF_MEDIA_PAUSE) == RF_MEDIA_OK);
  event(RF_MEDIA_POSITION, fake.id, seek, 0, 480000, 0);
  assert(view(s).position_ms == 5001);
  event(RF_MEDIA_PAUSED, fake.id, fake.serial, 5001, 480000, 0);
  assert(view(s).state == RF_MEDIA_SESSION_PAUSED && !fake.now.playing);
  event(RF_MEDIA_REMOTE, fake.id + 1, 0, 0, 0, 0);
  assert(view(s).state == RF_MEDIA_SESSION_PAUSED);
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

int main(void)
{
  projected_duration_is_not_an_engine_confirmation();
  denied_play_can_retry_without_repreparing();
  immutable_queue_advances_only_on_end();
  confirmed_transport_and_interruptions();
  resume_boundaries_and_long_remote_seek();
}
