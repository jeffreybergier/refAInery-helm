#include "media_adapter.h"

#include <emscripten.h>
#include <emscripten/threading.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(void *) == 4, "WASM32 media bridge");
_Static_assert(sizeof(RFMediaKey) == 2050 && offsetof(RFMediaCopy, revision) == 4100 &&
               offsetof(RFMediaCopy, mime) == 5125 && offsetof(RFMediaCopy, bytes) == 5256,
               "media copy layout");
_Static_assert(offsetof(RFMediaNow, label) == 8 && offsetof(RFMediaLabel, title) == 4100 &&
               offsetof(RFMediaLabel, channel) == 5125 && offsetof(RFMediaNow, position_ms) == 6160 &&
               offsetof(RFMediaNow, duration_ms) == 6168 && offsetof(RFMediaNow, rate) == 6176 &&
               offsetof(RFMediaNow, playing) == 6184 && offsetof(RFMediaNow, can_next) == 6204,
               "media metadata layout");
_Static_assert(offsetof(RFMediaLabel, artwork)==2050, "media artwork layout");

static int valid_text(const char *text, size_t cap, int required)
{
    if (!text || (required && !*text)) return 0;
    const unsigned char *p = (const unsigned char *)text;
    while (cap && *p) {
        unsigned lead = *p++;
        --cap;
        if (lead < 0x80) continue;
        if (lead < 0xc2 || lead > 0xf4) return 0;
        unsigned tail = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        if (cap <= tail) return 0;
        unsigned first = *p;
        if ((lead == 0xe0 && first < 0xa0) || (lead == 0xed && first >= 0xa0) ||
            (lead == 0xf0 && first < 0x90) || (lead == 0xf4 && first >= 0x90)) return 0;
        cap -= tail;
        while (tail--) if ((*p++ & 0xc0) != 0x80) return 0;
    }
    return cap != 0;
}

static int valid_key(const RFMediaKey *key)
{
    return valid_text(key->scope, sizeof key->scope, 1) && valid_text(key->id, sizeof key->id, 1);
}

static int valid_copy(const RFMediaCopy *copy)
{
    return copy && copy->bytes && valid_key(&copy->item) && valid_key(&copy->representation) &&
           valid_text(copy->revision, sizeof copy->revision, 1) && valid_text(copy->mime, sizeof copy->mime, 1);
}

// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-025, scope=range_start, role=Implementation)
struct RFMediaPlayer { RFMediaPlayerEventFn callback; void *context; };

/* Browser startup passes this same mounted scope to the media worker. */
EM_JS(int, rf_web_media_namespace, (char *out, size_t capacity), {
    const scope = Module.nocContext?.cacheScope;
    if (typeof scope !== 'string' || !scope || !out) return 0;
    const bytes = new TextEncoder().encode(scope);
    if (bytes.length >= capacity || bytes.includes(0)) return 0;
    Module.HEAPU8.set(bytes, out);
    Module.HEAPU8[out + bytes.length] = 0;
    return 1;
});

EM_JS(int, player_open, (RFMediaPlayer *p), { return Module.media?.open(p) ?? -10; });
EM_JS(void, player_load, (RFMediaPlayer *p, uint64_t id, const RFMediaCopy *copy, int64_t ms),
      { Module.media.load(p, BigInt.asUintN(64, id), copy, ms); });
EM_JS(int, player_control, (RFMediaPlayer *p, uint64_t id, uint64_t serial, int kind,
                           int64_t ms, double rate, int enabled),
      { return Module.media.control(p, BigInt.asUintN(64, id), BigInt.asUintN(64, serial),
                                    kind, ms, rate, !!enabled); });
EM_JS(void, player_surface, (RFMediaPlayer *p, int x, int y, int w, int h, int visible),
      { Module.media.surface(p, x, y, w, h, !!visible); });
EM_JS(void, player_now, (RFMediaPlayer *p, const RFMediaNow *now), { Module.media.now(p, now); });
EM_JS(void, player_foreground, (RFMediaPlayer *p, int fg), { Module.media.foreground(p, fg); });
EM_JS(void, player_unload, (RFMediaPlayer *p, uint64_t id),
      { Module.media.unload(p, BigInt.asUintN(64, id)); });
EM_JS(void, update_artwork, (unsigned slot,const RFMediaKey *key,const unsigned char *rgba,int w,int h),
      { Module.media?.artwork(slot,key,rgba,w,h); });

void rf_media_platform_artwork(unsigned slot,const RFMediaKey *key,const unsigned char *rgba,int w,int h)
{
    if (slot >= RF_MEDIA_ARTWORK_SLOTS) return;
    if (!key || !rgba || w<=0 || h<=0 || w>512 || h>512) update_artwork(slot,NULL,NULL,0,0);
    else if (valid_key(key)) update_artwork(slot,key,rgba,w,h);
}

EM_JS(void, player_close, (RFMediaPlayer *p), { Module.media.close(p); });

EMSCRIPTEN_KEEPALIVE
void rf_web_media_event(RFMediaPlayer *p, int kind, uint64_t id, uint64_t serial,
                        int64_t position, int64_t duration, double rate, int error,
                        int command, int64_t target)
{
    const RFMediaPlayerEvent event = {
        .kind = kind, .load_id = id, .serial = serial, .position_ms = position,
        .duration_ms = duration, .rate = rate, .error = error,
        .command = {.kind = command, .position_ms = target},
    };
    p->callback(p->context, &event);
}

RFMediaResult rf_media_player_open(RFMediaPlayer **out, RFMediaPlayerEventFn callback, void *context)
{
    if (!out || !callback || !emscripten_is_main_runtime_thread()) return RF_MEDIA_INVALID;
    RFMediaPlayer *p = malloc(sizeof *p);
    if (!p) return RF_MEDIA_NOMEM;
    *p = (RFMediaPlayer){callback, context};
    RFMediaResult result = player_open(p);
    if (result == RF_MEDIA_OK) *out = p;
    else free(p);
    return result;
}

RFMediaResult rf_media_player_load(RFMediaPlayer *p, uint64_t id, const RFMediaCopy *copy, int64_t start)
{
    if (!p || !id || start < 0 || !valid_copy(copy)) return RF_MEDIA_INVALID;
    player_load(p, id, copy, start);
    return RF_MEDIA_OK;
}

RFMediaResult rf_media_player_control(RFMediaPlayer *p, uint64_t id, uint64_t serial,
                                      const RFMediaCommand *command)
{
    if (!p || !id || !serial || !command) return RF_MEDIA_INVALID;
    switch (command->kind) {
    case RF_MEDIA_PLAY: case RF_MEDIA_PAUSE:
    case RF_MEDIA_AUDIO_ONLY: case RF_MEDIA_FULLSCREEN: case RF_MEDIA_FILL: break;
    case RF_MEDIA_SEEK: if (command->position_ms < 0) return RF_MEDIA_INVALID; break;
    case RF_MEDIA_RATE: if (!isfinite(command->rate) || command->rate <= 0) return RF_MEDIA_INVALID; break;
    default: return RF_MEDIA_INVALID;
    }
    return player_control(p, id, serial, command->kind,
                          command->kind == RF_MEDIA_SEEK ? command->position_ms : 0,
                          command->kind == RF_MEDIA_RATE ? command->rate : 0,
                          command->kind >= RF_MEDIA_AUDIO_ONLY ? command->enabled : 0);
}

void rf_media_player_surface(RFMediaPlayer *p, const RFMediaSurface *s)
{
    if (p && s) player_surface(p, s->x, s->y, s->w, s->h, s->visible);
}

void rf_media_player_now(RFMediaPlayer *p, const RFMediaNow *n)
{
    if (p) player_now(p, n && valid_text(n->label.title, sizeof n->label.title, 0) &&
                     valid_text(n->label.channel, sizeof n->label.channel, 0) ? n : NULL);
}

void rf_media_player_foreground(RFMediaPlayer *p, int foreground) { if (p) player_foreground(p, foreground); }
void rf_media_player_unload(RFMediaPlayer *p, uint64_t id) { if (p) player_unload(p, id); }
void rf_media_player_close(RFMediaPlayer *p) { if (p) { player_close(p); free(p); } }
// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-016, RF-SW-MEDIA-HELM-025, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-013, scope=range_start, role=Implementation)
struct RFMediaDisk { int in_records; };
enum DiskOp { OPEN, CLOSE, STAT, WRITE, COMMIT, DISCARD, REMOVE, USAGE, PUT, ERASE, NEXT,
              PODCAST_AVAILABLE, PODCAST_PERSIST };
typedef struct { void *data; size_t size; char id[RF_MEDIA_ID_CAP]; } Record;
_Static_assert(offsetof(RFMediaFileState, complete) == 8 && offsetof(RFMediaUsage, partial) == 8 &&
               offsetof(Record, id) == 8, "media disk output layout");

static RFMediaResult disk_call(enum DiskOp op, RFMediaDisk *disk, const void *target,
                               const void *data, size_t length, void *extra)
{
    if ((!disk && op != PODCAST_PERSIST) || (disk && disk->in_records) ||
        emscripten_is_main_runtime_thread()) return RF_MEDIA_INVALID;
    uint32_t mailbox[2] = {0};
    MAIN_THREAD_EM_ASM({
        if (!Module.media) {
            Module.HEAP32[($6 >>> 2) + 1] = -10;
            Atomics.store(Module.HEAP32, $6 >>> 2, 1);
        } else Module.media.disk($0, $1, $2, $3, $4, $5, $6);
    }, op, disk, target, data, length, extra, mailbox);
    while (!emscripten_atomic_load_u32(mailbox)) emscripten_futex_wait(mailbox, 0, 1000);
    return (int32_t)mailbox[1];
}

// @relation(RF-SW-HELM-POD-002, scope=range_start, role=Implementation)
int rf_podcast_wifi(void)
{
    return MAIN_THREAD_EM_ASM_INT({ return Module.media?.podcastWifi() ?? -1; });
}

int64_t rf_podcast_available(RFMediaDisk *disk)
{
    int64_t available = -1;
    return disk_call(PODCAST_AVAILABLE, disk, NULL, NULL, 0, &available) == RF_MEDIA_OK ?
        available : -1;
}

int rf_podcast_persist(int request)
{
    int result = disk_call(PODCAST_PERSIST, NULL, NULL, NULL, request != 0, NULL);
    return result == 0 || result == 1 ? result : -1;
}
// @relation(RF-SW-HELM-POD-002, scope=range_end)

RFMediaResult rf_media_disk_open(RFMediaDisk **out, const char *scope)
{
    if (!out || !valid_text(scope, RF_MEDIA_ID_CAP, 1)) return RF_MEDIA_INVALID;
    RFMediaDisk *disk = calloc(1, sizeof *disk);
    if (!disk) return RF_MEDIA_NOMEM;
    RFMediaResult result = disk_call(OPEN, disk, scope, NULL, 0, NULL);
    if (result == RF_MEDIA_OK) *out = disk;
    else free(disk);
    return result;
}

static RFMediaResult copy_call(enum DiskOp op, RFMediaDisk *disk, const RFMediaCopy *copy, void *out)
{
    if (!valid_copy(copy)) return RF_MEDIA_INVALID;
    return disk_call(op, disk, copy, NULL, 0, out);
}

RFMediaResult rf_media_disk_stat(RFMediaDisk *disk, const RFMediaCopy *copy, RFMediaFileState *out)
{
    return out ? copy_call(STAT, disk, copy, out) : RF_MEDIA_INVALID;
}

RFMediaResult rf_media_disk_write(RFMediaDisk *disk, const RFMediaCopy *copy,
                                   uint64_t offset, const void *data, size_t size)
{
    if (!valid_copy(copy) || !data || !size || size > RF_MEDIA_CHUNK_MAX ||
        offset > copy->bytes || size > copy->bytes - offset) return RF_MEDIA_INVALID;
    return disk_call(WRITE, disk, copy, data, size, &offset);
}

RFMediaResult rf_media_disk_commit(RFMediaDisk *d, const RFMediaCopy *c) { return copy_call(COMMIT, d, c, NULL); }
RFMediaResult rf_media_disk_discard(RFMediaDisk *d, const RFMediaCopy *c) { return copy_call(DISCARD, d, c, NULL); }
RFMediaResult rf_media_disk_remove(RFMediaDisk *d, const RFMediaCopy *c) { return copy_call(REMOVE, d, c, NULL); }

RFMediaResult rf_media_disk_usage(RFMediaDisk *disk, RFMediaUsage *out)
{
    return out ? disk_call(USAGE, disk, NULL, NULL, 0, out) : RF_MEDIA_INVALID;
}

RFMediaResult rf_media_disk_record_put(RFMediaDisk *disk, const char *id, const void *data, size_t size)
{
    if (!valid_text(id, RF_MEDIA_ID_CAP, 1) || !data) return RF_MEDIA_INVALID;
    return disk_call(PUT, disk, id, data, size, NULL);
}

RFMediaResult rf_media_disk_record_remove(RFMediaDisk *disk, const char *id)
{
    if (!valid_text(id, RF_MEDIA_ID_CAP, 1)) return RF_MEDIA_INVALID;
    return disk_call(ERASE, disk, id, NULL, 0, NULL);
}

RFMediaResult rf_media_disk_records(RFMediaDisk *disk, RFMediaRecordFn callback, void *context)
{
    if (!disk || !callback || disk->in_records) return RF_MEDIA_INVALID;
    char after[RF_MEDIA_ID_CAP] = "";
    for (;;) {
        Record entry = {0};
        RFMediaResult result = disk_call(NEXT, disk, after, NULL, 0, &entry);
        if (result != RF_MEDIA_OK) return result == RF_MEDIA_EMPTY ? RF_MEDIA_OK : result;
        disk->in_records = 1;
        result = callback(context, entry.id, entry.data, entry.size);
        disk->in_records = 0;
        free(entry.data);
        if (result != RF_MEDIA_OK) return result;
        memcpy(after, entry.id, sizeof after);
    }
}

void rf_media_disk_close(RFMediaDisk *disk)
{
    if (disk && disk_call(CLOSE, disk, NULL, NULL, 0, NULL) == RF_MEDIA_OK) free(disk);
}
// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-013, scope=range_end)
