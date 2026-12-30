#ifndef RF_MEDIA_ADAPTER_H
#define RF_MEDIA_ADAPTER_H
#include <stddef.h>
#include <stdint.h>

/* Player calls belong to the UI owner; callbacks are deferred and borrowed.
 * Disk calls belong to the worker. The mounted profile scopes both. */
// @relation(RF-SW-MEDIA-HELM-000, scope=range_start, role=Implementation)
#define RF_MEDIA_ID_CAP 1025
#define RF_MEDIA_TEXT_CAP 1025
#define RF_MEDIA_CHUNK_MAX (256u * 1024u)

typedef enum {
  RF_MEDIA_OK=0, RF_MEDIA_EMPTY=1, RF_MEDIA_PENDING=2,
  RF_MEDIA_INVALID=-1, RF_MEDIA_NOMEM=-2, RF_MEDIA_MISSING=-3,
  RF_MEDIA_DENIED=-4, RF_MEDIA_OFFLINE=-5, RF_MEDIA_BUSY=-6,
  RF_MEDIA_STALE=-7, RF_MEDIA_SPACE=-8, RF_MEDIA_IO=-9,
  RF_MEDIA_UNSUPPORTED=-10, RF_MEDIA_CORRUPT=-11
} RFMediaResult;
typedef struct { char scope[RF_MEDIA_ID_CAP], id[RF_MEDIA_ID_CAP]; } RFMediaKey;
typedef struct {
  RFMediaKey item, representation;
  char revision[RF_MEDIA_ID_CAP];
  char mime[128];
  uint64_t bytes;
} RFMediaCopy;
typedef struct RFMediaPlayer RFMediaPlayer;
typedef struct RFMediaDisk RFMediaDisk;
typedef enum {
  RF_MEDIA_START, RF_MEDIA_PLAY, RF_MEDIA_PAUSE, RF_MEDIA_STOP,
  RF_MEDIA_SEEK, RF_MEDIA_PREV, RF_MEDIA_NEXT, RF_MEDIA_RATE,
  RF_MEDIA_AUDIO_ONLY, RF_MEDIA_FULLSCREEN, RF_MEDIA_FILL
} RFMediaCommandKind;
typedef struct {
  RFMediaCommandKind kind;
  int64_t position_ms; /* SEEK */
  double rate;        /* RATE, positive finite */
  int enabled;        /* AUDIO_ONLY, FULLSCREEN, FILL */
} RFMediaCommand;
typedef enum {
  RF_MEDIA_READY, RF_MEDIA_STARTED, RF_MEDIA_POSITION, RF_MEDIA_PAUSED,
  RF_MEDIA_ENDED, RF_MEDIA_FAILED, RF_MEDIA_INTERRUPTED,
  RF_MEDIA_INTERRUPTION_ENDED, RF_MEDIA_REMOTE
} RFMediaEventKind;
typedef struct {
  RFMediaEventKind kind;
  uint64_t load_id, serial;
  int64_t position_ms, duration_ms;
  double rate;
  RFMediaResult error;
  int may_resume;
  RFMediaCommand command;
} RFMediaPlayerEvent;
typedef void (*RFMediaPlayerEventFn)(void *, const RFMediaPlayerEvent *);
typedef struct {
  RFMediaKey item, artwork;
  char title[RF_MEDIA_TEXT_CAP], channel[RF_MEDIA_TEXT_CAP];
} RFMediaLabel;
typedef struct { int x, y, w, h, visible; } RFMediaSurface;
typedef struct {
  uint64_t load_id;
  RFMediaLabel label;
  int64_t position_ms, duration_ms;
  double rate;
  int playing, can_play, can_pause, can_seek, can_prev, can_next;
} RFMediaNow;

RFMediaResult rf_media_player_open(RFMediaPlayer **, RFMediaPlayerEventFn, void *);
RFMediaResult rf_media_player_load(RFMediaPlayer *, uint64_t load_id,
    const RFMediaCopy *, int64_t start_ms);
#if defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)
/* Optional legacy iOS decoder reservation. Only for the current local
 * podcast's successor while audio is already playing. Never plays or
 * publishes a load; a subsequent exact-copy load can claim it. NULL clears. */
int rf_media_player_can_reserve(RFMediaPlayer *);
void rf_media_player_reserve(RFMediaPlayer *, const RFMediaCopy *);
#endif
RFMediaResult rf_media_player_control(RFMediaPlayer *, uint64_t load_id,
    uint64_t serial, const RFMediaCommand *);
void rf_media_player_surface(RFMediaPlayer *, const RFMediaSurface *);
void rf_media_player_now(RFMediaPlayer *, const RFMediaNow *); /* NULL clears */
/* Main-thread platform metadata cache. Pixels are a borrowed, decoded
 * credential-scoped RGBA raster (max 512x512). NULL clears the given slot. */
/* One 40-row video window, a 12-cover parent and player artwork fit
 * together. Keep the former 16 x 512² RGBA budget for resident images. */
enum { RF_MEDIA_ARTWORK_SLOTS=64, RF_MEDIA_ARTWORK_PIXELS=256*256 };
void rf_media_platform_artwork(unsigned slot,const RFMediaKey *,const unsigned char *rgba,int width,int height);
void rf_media_player_foreground(RFMediaPlayer *, int foreground);
void rf_media_player_unload(RFMediaPlayer *, uint64_t load_id);
void rf_media_player_close(RFMediaPlayer *);

typedef struct { uint64_t committed, partial; } RFMediaUsage;
typedef struct { uint64_t bytes; int complete; } RFMediaFileState;
typedef RFMediaResult (*RFMediaRecordFn)(void *, const char *id,
    const void *, size_t);
RFMediaResult rf_media_disk_open(RFMediaDisk **, const char *profile_namespace);
RFMediaResult rf_media_disk_stat(RFMediaDisk *, const RFMediaCopy *, RFMediaFileState *);
RFMediaResult rf_media_disk_write(RFMediaDisk *, const RFMediaCopy *,
    uint64_t offset, const void *, size_t);
RFMediaResult rf_media_disk_commit(RFMediaDisk *, const RFMediaCopy *);
RFMediaResult rf_media_disk_discard(RFMediaDisk *, const RFMediaCopy *); /* partial only */
RFMediaResult rf_media_disk_remove(RFMediaDisk *, const RFMediaCopy *);  /* exact complete copy */
RFMediaResult rf_media_disk_usage(RFMediaDisk *, RFMediaUsage *);
RFMediaResult rf_media_disk_record_put(RFMediaDisk *, const char *id,
    const void *, size_t);
RFMediaResult rf_media_disk_record_remove(RFMediaDisk *, const char *id);
RFMediaResult rf_media_disk_records(RFMediaDisk *, RFMediaRecordFn, void *);
void rf_media_disk_close(RFMediaDisk *);

// @relation(RF-SW-HELM-POD-002, scope=range_start, role=Implementation)
/* Worker-side platform observations. -1 means unknown/unsupported. */
int rf_podcast_wifi(void);                  /* 0 not Wi-Fi, 1 Wi-Fi */
int64_t rf_podcast_available(RFMediaDisk *); /* available bytes */
int rf_podcast_persist(int request);         /* 0 denied, 1 granted; request=0 queries */
/* podcast-stream uses the disk calls, but reserves at most 32 MiB in memory
 * across pending and leased copies and is excluded from durable usage.
 * Player release or profile close removes the copy from lookup. An existing
 * decoder lease remains valid until released. */
#define RF_PODCAST_STREAM_MAX (32u * 1024u * 1024u)
// @relation(RF-SW-HELM-POD-002, scope=range_end)
// @relation(RF-SW-MEDIA-HELM-000, scope=range_end)
#endif
