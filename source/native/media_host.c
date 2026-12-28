#include "media_host.h"
#include "media_storage.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Deterministic Linux host fake. Only this adapter's explicit fixture pump
 * runs a synchronous lease lookup; iOS/WASM use their real asynchronous lanes. */
struct RFMediaPlayer {
  RFMediaPlayerEventFn event;
  void *context;
  RFMediaCopy copy;
  RFMediaLease lease;
  RFMediaCommand command;
  uint64_t id, serial;
  int64_t position;
  double rate;
  int preparing, playing;
};

static char mounted[RF_MEDIA_ID_CAP];
static RFMediaPlayer *active;

RFMediaResult rf_media_host_mount(const char *ns)
{
  if (active) return RF_MEDIA_BUSY;
  size_t i = 0;
  if (ns) {
    while (i < sizeof mounted && ns[i]) ++i;
    if (!i || i == sizeof mounted) return RF_MEDIA_INVALID;
    memcpy(mounted, ns, i);
  }
  mounted[i] = '\0';
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_player_open(RFMediaPlayer **out, RFMediaPlayerEventFn event, void *context)
{
  if (!*mounted || !event || !out) return RF_MEDIA_INVALID;
  if (active) return RF_MEDIA_BUSY;
  RFMediaPlayer *p = calloc(1, sizeof *p);
  if (!p) return RF_MEDIA_NOMEM;
  p->event = event;
  p->context = context;
  *out = active = p;
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_player_load(RFMediaPlayer *p, uint64_t id, const RFMediaCopy *c, int64_t start)
{
  if (!id || !c || start < 0) return RF_MEDIA_INVALID;
  if (p->id) return RF_MEDIA_BUSY;
  p->id = id;
  p->copy = *c;
  p->position = start;
  p->rate = 1;
  p->preparing = 1;
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_player_control(RFMediaPlayer *p, uint64_t id, uint64_t serial,
    const RFMediaCommand *command)
{
  if (!command || !serial || !id) return RF_MEDIA_INVALID;
  if (id != p->id) return RF_MEDIA_STALE;
  switch (command->kind) {
    case RF_MEDIA_AUDIO_ONLY: case RF_MEDIA_FULLSCREEN: case RF_MEDIA_FILL: return RF_MEDIA_OK;
    case RF_MEDIA_PLAY: case RF_MEDIA_PAUSE: break;
    case RF_MEDIA_SEEK: if (command->position_ms < 0) return RF_MEDIA_INVALID; break;
    case RF_MEDIA_RATE: if (!isfinite(command->rate) || command->rate <= 0) return RF_MEDIA_INVALID; break;
    default: return RF_MEDIA_INVALID;
  }
  if (!p->lease.token || (p->serial && command->kind != RF_MEDIA_PAUSE)) return RF_MEDIA_BUSY;
  p->serial = serial;
  p->command = *command;
  return RF_MEDIA_OK;
}

// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-016, scope=range_start, role=Implementation)
void rf_media_host_pump(uint64_t elapsed_ms)
{
  RFMediaPlayer *p = active;
  if (!p || !p->id) return;
  RFMediaPlayerEvent e = {.kind = RF_MEDIA_POSITION, .load_id = p->id, .duration_ms = -1};
  if (p->preparing) {
    p->preparing = 0;
    e.error = rf_media_lease_acquire(mounted, &p->copy, &p->lease);
    e.kind = e.error == RF_MEDIA_OK ? RF_MEDIA_READY : RF_MEDIA_FAILED;
  } else if (p->serial) {
    e.serial = p->serial;
    p->serial = 0;
    switch (p->command.kind) {
      case RF_MEDIA_PLAY: p->playing = 1; e.kind = RF_MEDIA_STARTED; break;
      case RF_MEDIA_PAUSE: p->playing = 0; e.kind = RF_MEDIA_PAUSED; break;
      case RF_MEDIA_SEEK: p->position = p->command.position_ms; break;
      case RF_MEDIA_RATE: p->rate = p->command.rate; break;
      default: return;
    }
  } else if (p->playing && elapsed_ms) {
    double scaled = (double)elapsed_ms * p->rate;
    if (scaled >= (double)(INT64_MAX - p->position)) p->position = INT64_MAX;
    else p->position += (int64_t)scaled;
  } else return;
  e.position_ms = e.kind == RF_MEDIA_FAILED ? -1 : p->position;
  e.rate = p->rate;
  p->event(p->context, &e);
}
// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-016, scope=range_end)

void rf_media_player_surface(RFMediaPlayer *p, const RFMediaSurface *s) { (void)p; (void)s; }
void rf_media_player_now(RFMediaPlayer *p, const RFMediaNow *n) { (void)p; (void)n; }
void rf_media_player_foreground(RFMediaPlayer *p, int fg) { (void)p; (void)fg; }

void rf_media_player_unload(RFMediaPlayer *p, uint64_t id)
{
  if (!id || id != p->id) return;
  p->preparing = p->playing = 0;
  p->serial = p->id = 0;
  rf_media_lease_release(&p->lease);
}

void rf_media_player_close(RFMediaPlayer *p)
{
  if (!p) return;
  active = NULL;
  rf_media_player_unload(p, p->id);
  free(p);
}
