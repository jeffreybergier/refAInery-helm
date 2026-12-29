#include "media_adapter.h"
#include "noc_transport.h"

#include <assert.h>
#include <pthread.h>
#include <string.h>
#include <emscripten.h>

static int closed;
static const uint64_t load_id = UINT64_C(9007199254740993);
static RFMediaPlayer *player;
static char scope[RF_MEDIA_ID_CAP];
int rf_web_media_namespace(char *, size_t);

static void event(void *context, const RFMediaPlayerEvent *value)
{
    assert(context == &closed && !closed);
    assert(value->load_id == load_id);
    assert(value->kind == RF_MEDIA_FAILED && value->error == RF_MEDIA_MISSING);
    rf_media_player_close(player);
    closed = 1;
    EM_ASM({ Module.abiDone(); });
}

static RFMediaResult record(void *context, const char *id, const void *data, size_t size)
{
    assert(!strcmp(id, "record") && size == 2 && !memcmp(data, "ok", 2));
    ++*(int *)context;
    return RF_MEDIA_BUSY;
}

static int timed_cancel(void *deadline)
{
    return emscripten_get_now() >= *(const double *)deadline;
}

// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, scope=range_start, role=Test)
static void *worker(void *unused)
{
    (void)unused;
    RFMediaDisk *disk = NULL;
    assert(rf_media_disk_open(&disk, scope) == RF_MEDIA_OK);
    RFMediaCopy copy = {{"rec", "item"}, {"rec", "repr"}, "rev", "audio/wav", UINT64_C(9007199254740993)};
    assert(rf_media_disk_write(disk, &copy, 0, "ok", 2) == RF_MEDIA_OK);
    RFMediaFileState file = {0};
    assert(rf_media_disk_stat(disk, &copy, &file) == RF_MEDIA_OK && file.bytes == 2 && !file.complete);
    --copy.bytes;
    assert(rf_media_disk_stat(disk, &copy, &file) == RF_MEDIA_STALE);
    ++copy.bytes;
    assert(rf_media_disk_discard(disk, &copy) == RF_MEDIA_OK);
    assert(rf_media_disk_record_put(disk, "record", "ok", 2) == RF_MEDIA_OK);
    int seen = 0;
    assert(rf_media_disk_records(disk, record, &seen) == RF_MEDIA_BUSY && seen == 1);
    assert(rf_media_disk_record_remove(disk, "record") == RF_MEDIA_OK);
    // @relation(RF-SWT-REC-POD-002, scope=range_start, role=Test)
    int wifi = rf_podcast_wifi(), persisted = rf_podcast_persist(0);
    assert(wifi >= -1 && wifi <= 1 && persisted >= -1 && persisted <= 1);
    assert(rf_podcast_available(disk) > 0);
    RFMediaCopy podcast = {{"podcast", "episode"}, {"podcast", "ref"}, "v1", "audio/wav", 2};
    assert(rf_media_disk_write(disk, &podcast, 0, "ok", 2) == RF_MEDIA_OK);
    assert(rf_media_disk_commit(disk, &podcast) == RF_MEDIA_OK);
    assert(rf_media_disk_stat(disk, &podcast, &file) == RF_MEDIA_OK && file.bytes == 2 && file.complete);
    assert(rf_media_disk_remove(disk, &podcast) == RF_MEDIA_OK);
    strcpy(podcast.representation.scope, "podcast-stream");
    assert(rf_media_disk_write(disk, &podcast, 0, "ok", 2) == RF_MEDIA_OK);
    assert(rf_media_disk_commit(disk, &podcast) == RF_MEDIA_OK);
    assert(rf_media_disk_stat(disk, &podcast, &file) == RF_MEDIA_OK && file.complete);
    assert(rf_media_disk_remove(disk, &podcast) == RF_MEDIA_OK);
    // @relation(RF-SWT-REC-POD-002, scope=range_end)
    rf_media_disk_close(disk);
    unsigned char body[4] = {0};
    RFResponse generic = {0};
    assert(!rf_noc_request(NULL, "/api/rec/control", "{}", &generic));
    RFNocMediaResponse reply = {0};
    assert(rf_noc_media_get(NULL, "/api/file", "bytes=0-1", "\"rev\"", body, sizeof body,
                           &reply, NULL, NULL));
    assert(reply.status == 206 && reply.length == 2 && !strcmp(reply.etag, "\"rev\"") &&
           !strcmp(reply.content_range, "bytes 0-1/4") && !memcmp(body, "ok", 2));
    RFNocMediaResponse rejected = {0};
    body[0] = 42;
    assert(!rf_noc_media_get(NULL, "/api/file", NULL, NULL, body, 1, &rejected, NULL, NULL));
    assert(body[0] == 42 && !rejected.status);
    double deadline = emscripten_get_now() + 125;
    assert(!rf_noc_media_get(NULL, "/api/slow", NULL, NULL, body, sizeof body, &rejected,
                             timed_cancel, &deadline));
    assert(emscripten_get_now() < deadline + 1200 && body[0] == 42 && !rejected.status);
    MAIN_THREAD_EM_ASM({ Module.workerDone(); });
    return NULL;
}
// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, scope=range_end)

int main(void)
{
    assert(rf_web_media_namespace(scope, sizeof scope));
    pthread_t thread;
    assert(!pthread_create(&thread, NULL, worker, NULL));
    pthread_detach(thread);
    RFMediaCopy copy = {{"rec", "absent"}, {"rec", "repr"}, "rev", "audio/wav", 1};
    assert(rf_media_player_open(&player, event, &closed) == RF_MEDIA_OK);
    assert(rf_media_player_load(player, load_id, &copy, 0) == RF_MEDIA_OK);
    // @relation(RF-SWT-MEDIA-HELM-025, scope=range_start, role=Test)
    RFMediaNow now={.load_id=load_id,.rate=1,.label={.title="Fixture",.artwork={"rec","rca_fixture"}}};
    rf_media_player_now(player,&now);
    const unsigned char pixel[]={30,60,90,255};
    rf_media_platform_artwork(0,&now.label.artwork,pixel,1,1);
    assert(EM_ASM_INT({
      return !navigator.mediaSession ||
        navigator.mediaSession.metadata?.artwork[0]?.src.startsWith('data:image/png;base64,');
    }));
    rf_media_platform_artwork(0,NULL,NULL,0,0);
    assert(EM_ASM_INT({return !navigator.mediaSession || !navigator.mediaSession.metadata?.artwork.length;}));
    // @relation(RF-SWT-MEDIA-HELM-025, scope=range_end)
    assert(!closed);
    return 0;
}
