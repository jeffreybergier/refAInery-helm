#include "media_store.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Test double for opaque, independently durable platform records. Deliberately
 * enumerate in adapter insertion order, not worker order. */
typedef struct { char id[RF_MEDIA_ID_CAP]; unsigned char *bytes; size_t size; } Record;
struct RFMediaDisk { Record records[8]; size_t count; int fail_put; };

RFMediaResult rf_media_disk_record_put(RFMediaDisk *disk, const char *id,
    const void *bytes, size_t size)
{
  if (disk->fail_put) return RF_MEDIA_SPACE;
  size_t i = 0;
  while (i < disk->count && strcmp(disk->records[i].id, id)) ++i;
  assert(i < sizeof disk->records / sizeof *disk->records);
  Record *record = &disk->records[i];
  unsigned char *copy = malloc(size);
  assert(copy);
  memcpy(copy, bytes, size);
  free(record->bytes);
  *record = (Record){.bytes = copy, .size = size};
  strcpy(record->id, id);
  if (i == disk->count) ++disk->count;
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_disk_record_remove(RFMediaDisk *disk, const char *id)
{
  for (size_t i = 0; i < disk->count; ++i) {
    if (strcmp(disk->records[i].id, id)) continue;
    free(disk->records[i].bytes);
    disk->records[i] = disk->records[--disk->count];
    disk->records[disk->count] = (Record){0};
    break;
  }
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_disk_records(RFMediaDisk *disk, RFMediaRecordFn fn, void *ctx)
{
  for (size_t i = 0; i < disk->count; ++i) {
    const Record *r = &disk->records[i];
    RFMediaResult result = fn(ctx, r->id, r->bytes, r->size);
    if (result != RF_MEDIA_OK) return result;
  }
  return RF_MEDIA_OK;
}

static RFMediaKey key(const char *scope, const char *id)
{
  RFMediaKey k = {0};
  strcpy(k.scope, scope);
  strcpy(k.id, id);
  return k;
}

static RFMediaChange put(RFMediaTable table, const RFMediaRow *row)
{
  return (RFMediaChange){.table = table, .key = row->key, .row = row};
}

// @relation(RF-SWT-MEDIA-HELM-005, RF-SWT-MEDIA-HELM-008, scope=range_start, role=Test)
static void snapshots_are_atomic_and_leave_device_state(RFMediaStore *writer,
    RFMediaStore *reader, RFMediaDisk *disk)
{
  RFMediaRow playlist = {.key = key("rec", "playlist"), .refresh = RF_MEDIA_REFRESH_CURRENT};
  RFMediaRow device = {.key = key("rec", "local"), .state = RF_MEDIA_JOB_PAUSED};
  RFMediaChange initial[] = {put(RF_MEDIA_PLAYLISTS, &playlist), put(RF_MEDIA_DEVICE_JOBS, &device)};
  assert(rf_media_store_apply(writer, initial, 2, "checkpoint") == RF_MEDIA_OK);
  RFMediaRow staged = {.key = key("rec", "replacement"), .refresh = RF_MEDIA_REFRESH_INCOMPLETE};
  RFMediaChange change = put(RF_MEDIA_PLAYLISTS, &staged);
  RFMediaRow row = {0};
  assert(rf_media_store_snapshot_begin(writer) == RF_MEDIA_OK);
  assert(rf_media_store_snapshot_stage(writer, &change, 1) == RF_MEDIA_OK);
  assert(rf_media_store_get(reader, RF_MEDIA_PLAYLISTS, &staged.key, &row) == RF_MEDIA_MISSING);
  assert(rf_media_store_get(reader, RF_MEDIA_PLAYLISTS, &playlist.key, &row) == RF_MEDIA_OK);
  assert(row.refresh == RF_MEDIA_REFRESH_CURRENT);
  rf_media_store_snapshot_abort(writer); /* interrupted walk */
  assert(rf_media_store_snapshot_publish(writer) != RF_MEDIA_OK);
  assert(rf_media_store_get(reader, RF_MEDIA_PLAYLISTS, &playlist.key, &row) == RF_MEDIA_OK);

  assert(rf_media_store_snapshot_begin(writer) == RF_MEDIA_OK);
  assert(rf_media_store_snapshot_stage(writer, &change, 1) == RF_MEDIA_OK);
  assert(rf_media_store_snapshot_stage(writer, &change, 1) != RF_MEDIA_OK);
  assert(rf_media_store_snapshot_publish(writer) != RF_MEDIA_OK);
  RFMediaRow dangling = {.key = key("rec", "entry"), .playlist = staged.key};
  dangling.entry.label.item = key("rec", "absent-video");
  RFMediaChange next = put(RF_MEDIA_OCCURRENCES, &dangling);
  assert(rf_media_store_snapshot_begin(writer) == RF_MEDIA_OK);
  assert(rf_media_store_snapshot_stage(writer, &change, 1) == RF_MEDIA_OK);
  assert(rf_media_store_snapshot_stage(writer, &next, 1) == RF_MEDIA_OK);
  assert(rf_media_store_snapshot_publish(writer) != RF_MEDIA_OK);
  assert(rf_media_store_get(reader, RF_MEDIA_PLAYLISTS, &playlist.key, &row) == RF_MEDIA_OK);

  RFMediaChange invalid[] = {change, {.table = RF_MEDIA_ITEMS, .key = device.key}};
  assert(rf_media_store_apply(writer, invalid, 2, "must not advance") != RF_MEDIA_OK);
  assert(rf_media_store_get(reader, RF_MEDIA_PLAYLISTS, &staged.key, &row) == RF_MEDIA_MISSING);
  assert(rf_media_store_apply(reader, initial, 2, NULL) == RF_MEDIA_DENIED);
  assert(rf_media_store_snapshot_begin(writer) == RF_MEDIA_OK);
  assert(rf_media_store_snapshot_stage(writer, &change, 1) == RF_MEDIA_OK);
  assert(rf_media_store_snapshot_publish(writer) == RF_MEDIA_OK);
  assert(rf_media_store_get(reader, RF_MEDIA_PLAYLISTS, &playlist.key, &row) == RF_MEDIA_MISSING);
  assert(rf_media_store_get(reader, RF_MEDIA_PLAYLISTS, &staged.key, &row) == RF_MEDIA_OK);
  assert(rf_media_store_get(reader, RF_MEDIA_DEVICE_JOBS, &device.key, &row) == RF_MEDIA_OK);
  assert(row.state == RF_MEDIA_JOB_PAUSED && disk->count == 0);
}
// @relation(RF-SWT-MEDIA-HELM-005, RF-SWT-MEDIA-HELM-008, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-030, RF-SWT-MEDIA-HELM-011, scope=range_start, role=Test)
static void keyset_uses_complete_key_for_ties(RFMediaStore *store)
{
  const char *scopes[] = {"b", "a", "a"};
  const char *ids[] = {"x", "x", "xy"};
  RFMediaRow rows[3] = {0};
  RFMediaChange changes[6];
  for (size_t i = 0; i < 3; ++i) {
    rows[i].key = key(scopes[i], ids[i]);
    rows[i].activity_ms = INT64_MAX;
    rows[i].total_bytes = UINT64_MAX;
    rows[i].done_bytes = UINT64_C(0x8000000000000000);
    rows[i].actions = RF_MEDIA_ACTION_BIT(RF_MEDIA_REC_PAUSE);
    changes[i] = put(RF_MEDIA_HISTORY, rows + i);
    changes[i + 3] = put(RF_MEDIA_REC_JOBS, rows + i);
  }
  assert(rf_media_store_apply(store, changes, 6, NULL) == RF_MEDIA_OK);
  RFMediaQuery empty = {.table = RF_MEDIA_DEVICE_COPIES};
  RFMediaRow row = {0};
  RFMediaCursor cursor = {0};
  size_t count = 0;
  assert(rf_media_store_page(store, &empty, NULL, &row, SIZE_MAX / sizeof row + 1, &count, &cursor)
      == RF_MEDIA_INVALID);
  const size_t permutation[][3] = {{0, 2, 1}, {1, 2, 0}};
  for (size_t t = 0; t < 2; ++t) {
    RFMediaQuery q = {.table = t ? RF_MEDIA_REC_JOBS : RF_MEDIA_HISTORY};
    RFMediaCursor cursor = {0};
    for (size_t i = 0; i <= 3; ++i) {
      RFMediaRow row = {0};
      size_t count = 0;
      assert(rf_media_store_page(store, &q, i ? &cursor : NULL, &row, 1, &count, &cursor) == RF_MEDIA_OK);
      if (i == 3) { assert(count == 0); break; }
      size_t wanted = permutation[t][i];
      assert(count == 1 && !strcmp(row.key.scope, scopes[wanted]) && !strcmp(row.key.id, ids[wanted]));
      assert(cursor.time_ms == INT64_MAX && !strcmp(cursor.key.id, row.key.id));
      assert(row.total_bytes == UINT64_MAX && row.done_bytes == rows[0].done_bytes);
      assert(row.actions == RF_MEDIA_ACTION_BIT(RF_MEDIA_REC_PAUSE));
    }
  }
}
// @relation(RF-SWT-MEDIA-HELM-030, RF-SWT-MEDIA-HELM-011, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-004, RF-SWT-MEDIA-HELM-012, RF-SWT-MEDIA-HELM-021, RF-SWT-MEDIA-HELM-028, scope=range_start, role=Test)
static void queue_joins_local_revision_and_projected_view(RFMediaStore *writer, RFMediaStore *reader)
{
  RFMediaRow playlist = {.key = key("rec", "queue")};
  RFMediaRow item = {.key = key("rec", "video"), .entry = {.duration_ms = 900000, .bookmark_ms = 200000}};
  item.entry.label.item = item.key;
  strcpy(item.entry.label.title, "canonical label");
  strcpy(item.entry.viewing_basis, "5:8");
  RFMediaRow first = {.key = key("rec", "first"), .playlist = playlist.key, .ordinal = UINT64_C(1) << 63};
  first.entry.label.item = item.key;
  RFMediaRow second = first;
  second.key = key("rec", "second");
  second.ordinal = UINT64_MAX;
  RFMediaRow unavailable = {.key = key("rec", "placeholder"), .playlist = playlist.key};
  RFMediaRow copy = {.key = item.key, .device_playable = 1, .state = RF_MEDIA_JOB_COMPLETE};
  copy.entry.copy = (RFMediaCopy){.item = item.key, .representation = key("rec", "file"),
                                 .revision = "old-local", .mime = "video/mp4", .bytes = 400};
  item.rec_copy = copy.entry.copy;
  strcpy(item.rec_copy.revision, "new-remote");
  RFMediaChange catalog[] = {put(RF_MEDIA_PLAYLISTS, &playlist), put(RF_MEDIA_ITEMS, &item),
    put(RF_MEDIA_OCCURRENCES, &second), put(RF_MEDIA_OCCURRENCES, &first),
    put(RF_MEDIA_OCCURRENCES, &unavailable), put(RF_MEDIA_REC_COPIES, &item)};
  assert(rf_media_store_apply(writer, catalog, 6, NULL) == RF_MEDIA_OK);
  RFMediaVideo video;
  int total=0, loaded=0;
  assert(rf_media_store_video_count(reader,&playlist.key,&total)==RF_MEDIA_OK && total==2);
  assert(rf_media_store_video_window(reader,&playlist.key,NULL,1,&video,1,&loaded)==RF_MEDIA_OK && loaded==1);
  assert(!strcmp(video.occurrence.id,"second") && !strcmp(video.label.title,"canonical label"));
  assert(!video.playable && video.on_rec && video.duration_ms==900000);
  assert(rf_media_store_playable_count(reader)==0); /* Server-only representation. */
  assert(rf_media_store_video_window(reader,&playlist.key,NULL,2,&video,1,&loaded)==RF_MEDIA_OK && !loaded);
  RFMediaEntry *queue = NULL;
  size_t count = 1;
  assert(rf_media_store_queue(reader, &playlist.key, &queue, &count) == RF_MEDIA_EMPTY);
  assert(!queue && !count);
  RFMediaChange local = put(RF_MEDIA_DEVICE_COPIES, &copy);
  assert(rf_media_store_apply(writer, &local, 1, NULL) == RF_MEDIA_OK);
  assert(rf_media_store_video_window(reader,&playlist.key,NULL,0,&video,1,&loaded)==RF_MEDIA_OK && loaded==1);
  assert(video.playable && !strcmp(video.occurrence.id,"first"));
  assert(rf_media_store_playable_count(reader)==1); /* Two occurrences, one local video. */
  /* A transfer update refreshes the same window by seek, even deep in a list. */
  RFMediaCursor anchor={.key=video.occurrence,.ordinal=video.ordinal};
  assert(rf_media_store_video_window(reader,&playlist.key,&anchor,1,&video,1,&loaded)==RF_MEDIA_OK && loaded==1);
  assert(!strcmp(video.occurrence.id,"second"));
  anchor=(RFMediaCursor){.key=video.occurrence,.ordinal=video.ordinal};
  assert(rf_media_store_video_window(reader,&playlist.key,&anchor,0,&video,1,&loaded)==RF_MEDIA_OK && loaded==1);
  assert(!strcmp(video.occurrence.id,"second"));
  assert(rf_media_store_queue(reader, &playlist.key, &queue, &count) == RF_MEDIA_OK);
  assert(count == 2 && !strcmp(queue[0].occurrence.id, "first") && !strcmp(queue[1].occurrence.id, "second"));
  assert(!strcmp(queue[0].copy.revision, "old-local") && !strcmp(queue[1].label.title, "canonical label"));
  assert(queue[0].bookmark_ms == 200000 && !strcmp(queue[0].viewing_basis, "5:8"));
  RFMediaRow row = {0};
  assert(rf_media_store_get(reader, RF_MEDIA_ITEMS, &item.key, &row) == RF_MEDIA_OK);
  assert(row.device_playable && !strcmp(row.entry.copy.revision, "old-local") && !strcmp(row.rec_copy.revision, "new-remote"));
  local.remove = 1;
  assert(rf_media_store_apply(writer, &local, 1, NULL) == RF_MEDIA_OK);
  assert(rf_media_store_get(reader, RF_MEDIA_ITEMS, &item.key, &row) == RF_MEDIA_OK);
  assert(!row.device_playable && !row.entry.copy.revision[0] && !strcmp(row.rec_copy.revision, "new-remote"));
  assert(!strcmp(queue[1].copy.revision, "old-local"));
  rf_media_store_queue_free(queue);
}
// @relation(RF-SWT-MEDIA-HELM-004, RF-SWT-MEDIA-HELM-012, RF-SWT-MEDIA-HELM-021, RF-SWT-MEDIA-HELM-028, scope=range_end)

static int count_step(void *context)
{
  ++*(int *)context;
  return 0;
}

static void large_playlist_reads_stay_indexed(RFMediaStore *writer, RFMediaStore *reader, sqlite3 *db)
{
  enum { MEMBERS=4000 };
  RFMediaRow playlist={.key={"rec","scale"},.device_count=999};
  RFMediaRow item={.key={"rec","scale-video"},.entry.label.title="Canonical title"};
  RFMediaRow copy={.key=item.key,.device_playable=1,.entry.copy={.item=item.key,
    .representation={"rec","scale-file"},.revision="v2",.mime="video/mp4",.bytes=4}};
  RFMediaRow old_job={.key={"rec","zzz-old"},.activity_ms=7,.state=RF_MEDIA_JOB_PROCESSING,
    .entry.label.item=item.key};
  RFMediaRow tie={.key={"rec","zzz-tie"},.activity_ms=8,.state=RF_MEDIA_JOB_COMPLETE,
    .entry.label.item=item.key};
  RFMediaRow latest={.key={"rec","aaa-latest"},.activity_ms=8,.state=RF_MEDIA_JOB_FAILED,
    .job_failure=RF_MEDIA_JOB_PROVIDER_FAILED,.error=RF_MEDIA_OFFLINE,.entry.label.item=item.key};
  RFMediaRow device={.key={"device","job"},.activity_ms=3,.state=RF_MEDIA_JOB_FAILED,
    .job_failure=RF_MEDIA_JOB_NO_SPACE,.error=RF_MEDIA_SPACE,.entry.label.item=item.key};
  RFMediaChange initial[]={put(RF_MEDIA_PLAYLISTS,&playlist),put(RF_MEDIA_ITEMS,&item),
    put(RF_MEDIA_REC_JOBS,&old_job),put(RF_MEDIA_REC_JOBS,&tie),put(RF_MEDIA_REC_JOBS,&latest),
    put(RF_MEDIA_DEVICE_JOBS,&device)};
  assert(rf_media_store_apply(writer,initial,sizeof initial/sizeof *initial,NULL)==RF_MEDIA_OK);
  RFMediaRow *members=calloc(MEMBERS,sizeof *members);
  RFMediaChange *changes=calloc(MEMBERS,sizeof *changes);
  assert(members && changes);
  for (int i=0;i<MEMBERS;++i) {
    RFMediaRow *m=&members[i];
    m->key=key(i%2 ? "rec" : "other","entry");
    snprintf(m->key.id,sizeof m->key.id,"scale-%04d",i);
    m->playlist=playlist.key;
    m->ordinal=(uint64_t)i/2;
    if (i%20==1) m->entry.label.item=item.key; /* repeat downloaded video */
    else if (i%20!=0) m->entry.label.item=key("other",item.key.id); /* same ID in a different scope */
    changes[i]=put(RF_MEDIA_OCCURRENCES,m);
  }
  assert(rf_media_store_apply(writer,changes,MEMBERS,NULL)==RF_MEDIA_OK);
  free(changes); free(members);

  int work=0, count=0;
  RFMediaRow projected;
  /* Cache the legacy query first. An already open reader must switch plans
   * when the other connection publishes the complete set. */
  assert(rf_media_store_get(reader,RF_MEDIA_PLAYLISTS,&playlist.key,&projected)==RF_MEDIA_OK && !projected.device_count);
  assert(rf_media_store_video_count(reader,&playlist.key,&count)==RF_MEDIA_OK && count==MEMBERS-MEMBERS/20);
  assert(rf_media_store_upgrade_indexes(writer)==RF_MEDIA_OK);
  /* Exclude SQLite's one-time schema reload from steady-state work bounds. */
  assert(rf_media_store_get(reader,RF_MEDIA_PLAYLISTS,&playlist.key,&projected)==RF_MEDIA_OK && !projected.device_count);
  sqlite3_progress_handler(db,1,count_step,&work);
  assert(rf_media_store_get(reader,RF_MEDIA_PLAYLISTS,&playlist.key,&projected)==RF_MEDIA_OK && !projected.device_count);
  assert(work<250); /* No local copies: don't touch the membership range. */
  RFMediaChange local=put(RF_MEDIA_DEVICE_COPIES,&copy);
  assert(rf_media_store_apply(writer,&local,1,NULL)==RF_MEDIA_OK);
  work=0;
  RFMediaQuery q={.table=RF_MEDIA_PLAYLISTS};
  RFMediaCursor after={.key={"rec","replacement"}}, next;
  size_t rows=0;
  assert(rf_media_store_page(reader,&q,&after,&projected,1,&rows,&next)==RF_MEDIA_OK && rows==1);
  assert(!strcmp(projected.key.id,"scale") && projected.device_count==MEMBERS/20);
  assert(work<1500); /* Sparse local copies: seek matching occurrences, including duplicates. */
  assert(rf_media_store_video_count(reader,&playlist.key,&count)==RF_MEDIA_OK && count==MEMBERS-MEMBERS/20);
  RFMediaVideo video;
  int loaded=0;
  work=0;
  assert(rf_media_store_video_window(reader,&playlist.key,NULL,count-19,&video,1,&loaded)==RF_MEDIA_OK && loaded==1);
  assert(work<5*count); /* Skip through the video index, leaving payload joins to the selected row. */
  assert(!strcmp(video.occurrence.id,"scale-3981") && !strcmp(video.label.title,"Canonical title") && video.playable);
  assert(!strcmp(video.rec.key.id,latest.key.id) && video.rec.updated==8 && video.rec.failure==RF_MEDIA_JOB_PROVIDER_FAILED);
  assert(!strcmp(video.device.key.id,device.key.id) && video.device.error==RF_MEDIA_SPACE);
  sqlite3_progress_handler(db,0,NULL,NULL);

  assert(rf_media_store_item_job(reader,RF_MEDIA_REC_JOBS,&item.key,1,&projected)==RF_MEDIA_OK);
  assert(!strcmp(projected.key.id,old_job.key.id));
  assert(rf_media_store_item_job(reader,RF_MEDIA_REC_JOBS,&item.key,0,&projected)==RF_MEDIA_OK);
  assert(!strcmp(projected.key.id,latest.key.id));

  /* Exercise the larger local-library path with out-of-playlist copies. */
  RFMediaRow extras[140];
  RFMediaChange more[140];
  for (size_t i=0;i<sizeof extras/sizeof *extras;i++) {
    extras[i]=copy;
    snprintf(extras[i].key.id,sizeof extras[i].key.id,"scale-copy-%zu",i);
    extras[i].entry.copy.item=extras[i].key;
    more[i]=put(RF_MEDIA_DEVICE_COPIES,&extras[i]);
  }
  assert(rf_media_store_apply(writer,more,sizeof more/sizeof *more,NULL)==RF_MEDIA_OK);
  assert(rf_media_store_get(reader,RF_MEDIA_PLAYLISTS,&playlist.key,&projected)==RF_MEDIA_OK);
  assert(projected.device_count==MEMBERS/20);
  copy.device_playable=0;
  assert(rf_media_store_apply(writer,&local,1,NULL)==RF_MEDIA_OK);
  assert(rf_media_store_get(reader,RF_MEDIA_PLAYLISTS,&playlist.key,&projected)==RF_MEDIA_OK && !projected.device_count);
}

typedef struct { RFMediaIntent intents[3]; size_t count; RFMediaResult stop; } Replay;
static RFMediaResult collect(void *context, const RFMediaIntent *intent)
{
  Replay *replay = context;
  assert(replay->count < 3);
  replay->intents[replay->count++] = *intent;
  return replay->stop;
}

// @relation(RF-SWT-MEDIA-HELM-007, RF-SWT-MEDIA-HELM-009, RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-029, scope=range_start, role=Test)
static void recover_after_projection_loss(RFMediaDisk *disk)
{
  RFStore db;
  RFMediaStore *store = NULL, *reader = NULL;
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK);
  assert(rf_media_store_open(&store, &db, disk) == RF_MEDIA_OK);
  assert(rf_media_store_open(&reader, &db, NULL) == RF_MEDIA_OK);
  RFMediaIntent transfer = {.id = "transfer", .order = "0002", .request.action = RF_MEDIA_DEVICE_DOWNLOAD,
    .acquisition = RF_MEDIA_JOB_COMPLETE, .transfer = RF_MEDIA_JOB_TRANSFERRING,
    .rec_job = key("rec", "rec-job"), .receipt = "acknowledged", .offset = UINT64_MAX - 10};
  transfer.request.key = key("rec", "local-video");
  transfer.source = (RFMediaCopy){.item = transfer.request.key, .representation = key("rec", "file"),
    .revision = "revision", .mime = "video/mp4", .bytes = UINT64_MAX};
  RFMediaIntent observation = {.id = "observation", .order = "0001", .frozen = 1,
    .base_version = UINT64_MAX, .history_epoch = UINT64_C(1) << 63,
    .wire_play_id = "12345678-1234-4567-8abc-123456789012", .request.action = RF_MEDIA_SEND_OBSERVATION,
    .request.observation = {.kind = RF_MEDIA_OBS_SEEK, .item = key("rec", "video"), .duration_ms = -1,
      .position_ms = INT64_MAX, .observed_unix_ms = -1, .play_id = UINT64_MAX, .sequence = 5,
      .bookmark = RF_MEDIA_BOOKMARK_KEEP, .basis = "captured"}};
  assert(rf_media_store_intent_put(reader, &observation) == RF_MEDIA_DENIED);
  RFMediaIntent unsafe = transfer;
  unsafe.source.revision[0] = 0;
  assert(rf_media_store_intent_put(store, &unsafe) == RF_MEDIA_INVALID);
  unsafe = transfer;
  unsafe.source.item = key("other-scope", "local-video");
  assert(rf_media_store_intent_put(store, &unsafe) == RF_MEDIA_INVALID);
  assert(disk->count == 0);
  assert(rf_media_store_intent_put(store, &transfer) == RF_MEDIA_OK);
  assert(rf_media_store_intent_put(store, &observation) == RF_MEDIA_OK);
  transfer.transfer = RF_MEDIA_JOB_CANCELLED;
  assert(rf_media_store_intent_put(store, &transfer) == RF_MEDIA_OK);
  disk->fail_put = 1;
  transfer.transfer = RF_MEDIA_JOB_FAILED;
  assert(rf_media_store_intent_put(store, &transfer) == RF_MEDIA_SPACE);
  disk->fail_put = 0;
  rf_media_store_close(reader);
  rf_media_store_close(store);
  rf_store_close(&db); /* disposable projection is gone; disk records remain */

  assert(rf_store_open(&db, ":memory:") == SQLITE_OK);
  assert(rf_media_store_open(&store, &db, disk) == RF_MEDIA_OK);
  Replay replay = {0};
  assert(rf_media_store_intents(store, collect, &replay) == RF_MEDIA_OK && replay.count == 2);
  const RFMediaIntent *first = replay.intents, *second = replay.intents + 1;
  assert(!strcmp(first->id, observation.id) && !strcmp(first->wire_play_id, observation.wire_play_id));
  assert(first->frozen && first->base_version == UINT64_MAX && first->history_epoch == observation.history_epoch);
  assert(first->request.observation.position_ms == INT64_MAX && first->request.observation.duration_ms == -1);
  assert(first->request.observation.play_id == UINT64_MAX && !strcmp(first->request.observation.basis, "captured"));
  assert(!strcmp(second->id, transfer.id) && second->transfer == RF_MEDIA_JOB_CANCELLED);
  assert(second->acquisition == RF_MEDIA_JOB_COMPLETE && second->offset == transfer.offset);
  assert(second->source.bytes == UINT64_MAX && !strcmp(second->source.revision, "revision"));
  assert(!strcmp(second->receipt, "acknowledged") && !strcmp(second->rec_job.id, "rec-job"));
  assert(rf_media_store_snapshot_begin(store) == RF_MEDIA_OK);
  assert(rf_media_store_snapshot_publish(store) == RF_MEDIA_OK && disk->count == 2);
  replay.count = 0;
  replay.stop = RF_MEDIA_BUSY;
  assert(rf_media_store_intents(store, collect, &replay) == RF_MEDIA_BUSY && replay.count == 1);
  replay.count = 0;
  replay.stop = RF_MEDIA_OK;
  disk->records[0].bytes[disk->records[0].size / 2] ^= 1;
  assert(rf_media_store_intents(store, collect, &replay) == RF_MEDIA_CORRUPT && replay.count == 0);
  assert(rf_media_store_intent_remove(store, "transfer") == RF_MEDIA_OK);
  assert(rf_media_store_intent_remove(store, "transfer") == RF_MEDIA_OK);
  assert(rf_media_store_intent_remove(store, "observation") == RF_MEDIA_OK && disk->count == 0);

  /* A completed journal record carries enough exact identity to rebuild the
   * device index after the worker checks the disk, with no catalog at all. */
  strcpy(transfer.id, "completed-download");
  strcpy(transfer.order, "0003");
  transfer.transfer = RF_MEDIA_JOB_COMPLETE;
  transfer.offset = transfer.source.bytes;
  assert(rf_media_store_intent_put(store, &transfer) == RF_MEDIA_OK);
  replay.count = 0;
  assert(rf_media_store_intents(store, collect, &replay) == RF_MEDIA_OK && replay.count == 1);
  const RFMediaIntent *completed = replay.intents;
  assert(completed->transfer == RF_MEDIA_JOB_COMPLETE && completed->source.bytes == UINT64_MAX);
  assert(completed->offset == completed->source.bytes && !strcmp(completed->source.revision, "revision"));
  RFMediaRow row = {0};
  assert(rf_media_store_get(store, RF_MEDIA_DEVICE_COPIES, &transfer.source.item, &row) == RF_MEDIA_MISSING);
  RFMediaRow verified = {.key = completed->source.item, .entry.copy = completed->source,
    .device_playable = 1, .state = RF_MEDIA_JOB_COMPLETE};
  RFMediaChange rebuild = put(RF_MEDIA_DEVICE_COPIES, &verified);
  assert(rf_media_store_apply(store, &rebuild, 1, NULL) == RF_MEDIA_OK);
  assert(rf_media_store_get(store, RF_MEDIA_DEVICE_COPIES, &transfer.source.item, &row) == RF_MEDIA_OK);
  assert(row.device_playable && !strcmp(row.entry.copy.revision, "revision"));
  assert(rf_media_store_intent_remove(store, transfer.id) == RF_MEDIA_OK);
  rf_media_store_close(store);
  rf_store_close(&db);
}
// @relation(RF-SWT-MEDIA-HELM-007, RF-SWT-MEDIA-HELM-009, RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-029, scope=range_end)

static void legacy_catalog_reads_during_writer_lock(RFMediaDisk *disk)
{
  char path[] = "/tmp/helm-media-upgrade-XXXXXX";
  int fd=mkstemp(path);
  assert(fd>=0 && close(fd)==0);
  RFStore db, ui, peer;
  RFMediaStore *writer=NULL, *reader=NULL;
  assert(rf_store_open(&db,path)==SQLITE_OK);
  assert(rf_media_store_open(&writer,&db,disk)==RF_MEDIA_OK);
  /* cffe061 has the same payload/checkpoint schema and only the two full
   * indexes. Remove the three optional indexes before seeding real rows. */
  assert(sqlite3_exec(db.db,"DROP INDEX IF EXISTS media_video_seek_v1;"
    "DROP INDEX IF EXISTS media_video_item_v1; DROP INDEX IF EXISTS media_playable_v1;",
    NULL,NULL,NULL)==SQLITE_OK);
  RFMediaRow playlist={.key={"rec","queue"}};
  RFMediaRow item={.key={"rec","video"}};
  RFMediaRow first={.key={"rec","first"},.playlist=playlist.key,.entry.label.item=item.key};
  RFMediaRow second=first;
  second.key=key("rec","second");
  second.ordinal=2;
  RFMediaRow placeholder={.key={"rec","placeholder"},.playlist=playlist.key,.ordinal=1};
  RFMediaRow copy={.key=item.key,.device_playable=1,.entry.copy={.item=item.key,
    .representation={"rec","file"},.revision="old-local",.mime="video/mp4",.bytes=400}};
  RFMediaChange rows[]={put(RF_MEDIA_PLAYLISTS,&playlist),put(RF_MEDIA_ITEMS,&item),
    put(RF_MEDIA_OCCURRENCES,&first),put(RF_MEDIA_OCCURRENCES,&second),
    put(RF_MEDIA_OCCURRENCES,&placeholder),put(RF_MEDIA_DEVICE_COPIES,&copy)};
  assert(rf_media_store_apply(writer,rows,sizeof rows/sizeof *rows,"legacy-checkpoint")==RF_MEDIA_OK);
  rf_media_store_close(writer);
  rf_store_close(&db);

  assert(rf_store_open(&ui,path)==SQLITE_OK);
  assert(rf_store_open(&db,path)==SQLITE_OK);
  assert(rf_store_open(&peer,path)==SQLITE_OK);
  assert(sqlite3_exec(peer.db,"BEGIN IMMEDIATE",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_media_store_open(&writer,&db,disk)==RF_MEDIA_OK);
  assert(rf_media_store_upgrade_indexes(writer)==RF_MEDIA_BUSY);
  RFMediaResult rc=rf_media_store_open(&reader,&ui,NULL);
  if (rc!=RF_MEDIA_OK) fprintf(stderr,"legacy reader open while writer holds WAL: %d\n",rc);
  assert(rc==RF_MEDIA_OK && reader);
  for (int i=0;i<4;++i) {
    RFMediaQuery q={.table=RF_MEDIA_PLAYLISTS};
    RFMediaCursor cursor={0};
    RFMediaRow row;
    size_t count=0;
    assert(rf_media_store_page(reader,&q,NULL,&row,1,&count,&cursor)==RF_MEDIA_OK && count==1);
    assert(!strcmp(row.key.id,"queue") && row.device_count==2);
    assert(rf_media_store_get(reader,RF_MEDIA_PLAYLISTS,&playlist.key,&row)==RF_MEDIA_OK && row.device_count==2);
    int total=0, loaded=0;
    RFMediaVideo video;
    assert(rf_media_store_video_count(reader,&playlist.key,&total)==RF_MEDIA_OK && total==2);
    assert(rf_media_store_video_window(reader,&playlist.key,NULL,1,&video,1,&loaded)==RF_MEDIA_OK && loaded==1);
    assert(video.playable && !strcmp(video.occurrence.id,"second"));
    if (i==0) {
      assert(sqlite3_exec(peer.db,"COMMIT; CREATE INDEX media_video_seek_v1 ON "
        "media_rows_v1(parent_scope,parent_id,seek,item_id) WHERE kind=1 AND item_id<>'';",
        NULL,NULL,NULL)==SQLITE_OK); /* partially upgraded */
    } else if (i==1) {
      assert(rf_media_store_upgrade_indexes(writer)==RF_MEDIA_OK);
      assert(rf_media_store_upgrade_indexes(writer)==RF_MEDIA_OK);
    } else if (i==2) {
      assert(sqlite3_exec(peer.db,"DROP INDEX media_playable_v1",NULL,NULL,NULL)==SQLITE_OK);
    }
  }
  sqlite3_stmt *checkpoint=NULL;
  assert(sqlite3_prepare_v2(peer.db,"SELECT token FROM media_checkpoint_v1 WHERE slot=1",-1,&checkpoint,NULL)==SQLITE_OK);
  assert(sqlite3_step(checkpoint)==SQLITE_ROW && !strcmp((const char *)sqlite3_column_text(checkpoint,0),"legacy-checkpoint"));
  sqlite3_finalize(checkpoint);
  rf_media_store_close(reader);
  rf_media_store_close(writer);
  rf_store_close(&db);
  rf_store_close(&peer);
  rf_store_close(&ui);
  assert(unlink(path)==0);
}

#include "media_open_bench.h"

static void large_legacy_catalog_skips_optional_indexes(RFMediaDisk *disk)
{
  enum { MEMBERS=17000 };
  char path[]="/tmp/helm-media-large-XXXXXX";
  int fd=mkstemp(path);
  assert(fd>=0 && close(fd)==0);
  RFStore db, peer, ui;
  RFMediaStore *writer=NULL, *reader=NULL;
  RFMediaKey playlist={"rec","large-legacy"};
  assert(rf_store_open(&db,path)==SQLITE_OK);
  assert(rf_media_store_open(&writer,&db,disk)==RF_MEDIA_OK);
  bench_catalog_seed(writer,playlist,MEMBERS);
  assert(rf_store_connect(&peer,path)==SQLITE_OK);
  assert(rf_store_begin(&peer)==SQLITE_OK);
  assert(sqlite3_exec(peer.db,"CREATE TABLE startup_barrier(x)",NULL,NULL,NULL)==SQLITE_OK);
  /* The large-catalog decision should not even need the writer slot. */
  assert(rf_media_store_upgrade_indexes(writer)==RF_MEDIA_OK);
  assert(rf_store_connect(&ui,path)==SQLITE_OK);
  assert(rf_media_store_open(&reader,&ui,NULL)==RF_MEDIA_OK);
  assert(sqlite3_busy_timeout(ui.db,0)==SQLITE_OK);
  bench_catalog_read(reader,playlist,MEMBERS,"large legacy under schema lock");
  assert(rf_store_rollback(&peer)==SQLITE_OK);
  assert(rf_media_store_upgrade_indexes(writer)==RF_MEDIA_OK);
  sqlite3_stmt *q=NULL;
  assert(sqlite3_prepare_v2(peer.db,"SELECT count(*) FROM sqlite_master WHERE name IN "
    "('media_video_seek_v1','media_video_item_v1','media_playable_v1')",-1,&q,NULL)==SQLITE_OK);
  assert(sqlite3_step(q)==SQLITE_ROW && sqlite3_column_int(q,0)==0);
  sqlite3_finalize(q);
  rf_media_store_close(reader); rf_media_store_close(writer);
  rf_store_close(&ui); rf_store_close(&peer); rf_store_close(&db);
  assert(unlink(path)==0);
}

int main(int argc,char **argv)
{
  if (argc==2 && !strcmp(argv[1],"--bench-open")) { bench_media_open(); return 0; }
  assert(argc==1);
  RFMediaDisk disk = {0};
  legacy_catalog_reads_during_writer_lock(&disk);
  large_legacy_catalog_skips_optional_indexes(&disk);
  char path[] = "/tmp/helm-media-store-XXXXXX";
  int fd = mkstemp(path);
  assert(fd >= 0 && close(fd) == 0);
  RFStore writer_db, reader_db;
  assert(rf_store_open(&writer_db, path) == SQLITE_OK);
  assert(rf_store_open(&reader_db, path) == SQLITE_OK);
  RFMediaStore *writer = NULL, *reader = NULL;
  assert(rf_media_store_open(&reader, &reader_db, NULL) == RF_MEDIA_MISSING && !reader);
  assert(rf_media_store_open(&writer, &writer_db, &disk) == RF_MEDIA_OK);
  assert(rf_media_store_open(&reader, &reader_db, NULL) == RF_MEDIA_OK);
  snapshots_are_atomic_and_leave_device_state(writer, reader, &disk);
  keyset_uses_complete_key_for_ties(writer);
  queue_joins_local_revision_and_projected_view(writer, reader);
  large_playlist_reads_stay_indexed(writer, reader, reader_db.db);
  rf_media_store_close(reader);
  rf_media_store_close(writer);
  rf_store_close(&reader_db);
  rf_store_close(&writer_db);
  assert(unlink(path) == 0);
  recover_after_projection_loss(&disk);
  puts("media store: projection, queue and durable outbox passed");
  return 0;
}
