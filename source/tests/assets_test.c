#include "noc_assets.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static RFStore db;
static RFAsset key = { .room = "A", .part = -1 };
static const char bytes[] = "abcd";

static void put(const char *event, int kind, int stamp)
{
  strcpy(key.event, event);
  key.kind = kind;
  assert(rf_asset_save(&db, &key, bytes, 4, stamp, 10));
}
static int hit(const char *event, int stamp)
{
  strcpy(key.event, event);
  size_t n = 0;
  char *copy = rf_asset_read(&db, &key, stamp, &n);
  if (!copy) return 0;
  assert(n == 4 && !memcmp(copy, bytes, n));
  free(copy);
  return 1;
}
static void photo(const char *event, int64_t stamp, int available)
{
  assert(rf_store_entry(&db, RF_MESS, "A", event, stamp, "X", "") == SQLITE_OK);
  assert(rf_store_entry_meta(&db, RF_MESS, "A", event, 0, 0, "", "image", "", available, "", "") == SQLITE_OK);
}

static void recent_photos(void)
{
  const int64_t now = time(NULL), window = 60 * 86400;
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK);
  /* Model the previous schema with a cached original and an uncached one. */
  assert(rf_assets_init(&db));
  photo("$cached", now - 86400, 1);
  put("$cached", RF_ORIGINAL, 1);
  assert(sqlite3_exec(db.db, "DROP INDEX asset_photo_expiry; ALTER TABLE noc_assets DROP COLUMN recent_until;"
    "DELETE FROM noc_usage WHERE kind=5", NULL, NULL, NULL) == SQLITE_OK);
  photo("$fresh", (now - window + 60) * 1000, 1);
  photo("$old", (now - window) * 1000, 1);
  photo("$hidden", now, 0);
  assert(rf_assets_init(&db));
  RFAsset work;
  assert(rf_asset_next(&db, now, &work) && !strcmp(work.event, "$fresh"));
  assert(work.part == -1 && work.kind == RF_RECENT_PHOTO);
  int64_t source = rf_asset_photo_acquire(&db, &work);
  assert(source && rf_asset_photo_save(&db, &work, bytes, 4, now, 10, source));
  assert(rf_assets_init(&db) && !rf_asset_next(&db, now, &work));
  put("first", RF_ORIGINAL, 2);
  put("second", RF_ORIGINAL, 3);
  put("third", RF_ORIGINAL, 4);
  assert(!hit("first", 5) && hit("second", 5) && hit("third", 5) && hit("$fresh", 6));
  assert(hit("$cached", 6) && rf_asset_kind(&db, &key) == RF_RECENT_PHOTO);
  assert(!rf_asset_next(&db, now + 59, &work) && rf_asset_kind(&db, &work) == RF_RECENT_PHOTO);
  assert(rf_assets_age_photos(&db, now + 60, 10));
  assert(rf_asset_kind(&db, &work) == RF_ORIGINAL);
  assert(rf_asset_photo_acquire(&db, &work) == source && hit("$fresh", 6));
  assert(!hit("second", 6) && hit("third", 6));

  /* Neither queued nor deferred work should fetch an aged-out original. */
  int64_t stamp = now - window + 120;
  photo("$retry", stamp, 1);
  assert(rf_asset_schedule_photo(&db, "A", "$retry", stamp, now));
  assert(rf_asset_next(&db, now, &work) && !strcmp(work.event, "$retry"));
  assert(rf_asset_defer(&db, &work, now + 300));
  assert(rf_asset_schedule_photo(&db, "A", "$retry", stamp, now));
  assert(!rf_asset_next(&db, now + 1, &work));
  photo("$pending", stamp, 1);
  assert(rf_asset_schedule_photo(&db, "A", "$pending", stamp, now));
  assert(!rf_asset_next(&db, now + 120, &work) && !rf_asset_next(&db, now + 300, &work));
  assert(rf_asset_kind(&db, &work) == RF_ORIGINAL);

  /* An explicit clear is not undone by replay. */
  photo("$clear", now, 1);
  assert(rf_asset_schedule_photo(&db, "A", "$clear", now, now));
  assert(rf_asset_next(&db, now, &work) && !strcmp(work.event, "$clear"));
  source = rf_asset_photo_acquire(&db, &work);
  assert(rf_asset_photo_save(&db, &work, bytes, 4, now, 1, source));
  assert(rf_assets_clear(&db) && !hit("$clear", 7));
  assert(rf_asset_schedule_photo(&db, "A", "$clear", now, now));
  assert(!rf_asset_next(&db, now, &work));
  rf_store_close(&db);
}

static void download_priority(void)
{
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK && rf_assets_init(&db));
  /* Reproduce a long-standing pack queue, with new visual work behind it. */
  assert(rf_asset_schedule(&db, "A", "pack:p/x", 0, RF_OWNED));
  assert(rf_asset_schedule(&db, "A", "$sticker", -1, RF_VISUAL));
  assert(rf_asset_schedule(&db, "A", "$emoji", 1, RF_VISUAL));
  assert(rf_asset_schedule_photo(&db, "A", "$photo", 100, 100));
  RFAsset work;
  assert(rf_asset_next(&db, 100, &work) && !strcmp(work.event, "$photo"));
  assert(rf_asset_defer(&db, &work, 120));
  RFChatAssetCounts counts;
  assert(rf_chat_counts(&db, 110, &counts));
  assert(!counts.photos.pending && counts.photos.deferred == 1 && counts.packs.pending == 1);
  assert(counts.received.pending == 2 && !counts.received.deferred);
  assert(rf_asset_next(&db, 110, &work) && !strcmp(work.event, "$sticker"));
  assert(rf_asset_defer(&db, &work, -1));
  assert(rf_asset_next(&db, 110, &work) && !strcmp(work.event, "$emoji"));
  assert(rf_asset_defer(&db, &work, -1));
  assert(rf_asset_next(&db, 110, &work) && work.kind == RF_OWNED);
  assert(rf_asset_next(&db, 120, &work) && work.kind == RF_RECENT_PHOTO);
  assert(rf_chat_counts(&db, 120, &counts) && counts.photos.pending == 1 && !counts.photos.deferred);
  assert(rf_asset_next(&db, 100 + 60*86400, &work) && work.kind == RF_OWNED);
  assert(rf_chat_counts(&db, 100 + 60*86400, &counts) && !counts.photos.pending && !counts.received.pending);
  rf_store_close(&db);
}

static void display_upgrade(void)
{
  int64_t now = time(NULL);
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK && rf_assets_init(&db));
  photo("$legacy", now, 1);
  assert(rf_asset_schedule_photo(&db,"A","$legacy",now,now));
  RFAsset work;
  assert(rf_asset_next(&db,now,&work));
  int64_t source = rf_asset_photo_acquire(&db,&work);
  assert(rf_asset_photo_save(&db,&work,bytes,4,now,10,source));
  assert(!sqlite3_exec(db.db,"ALTER TABLE noc_assets DROP COLUMN failures; ALTER TABLE noc_assets DROP COLUMN issue",NULL,NULL,NULL));
  assert(rf_assets_init(&db) && rf_asset_next(&db,now,&work));
  RFChatAssetCounts counts;
  assert(rf_chat_counts(&db,now,&counts) && counts.photos.pending==1 && !counts.photos.cached);
  assert(hit("$legacy",1) && rf_asset_photo_acquire(&db,&work)==source);
  assert(rf_asset_defer(&db,&work,-1) && rf_assets_init(&db) && !rf_asset_next(&db,now,&work));
  assert(rf_chat_counts(&db,now,&counts) && counts.photos.cached==1 && !counts.photos.pending);
  assert(rf_asset_schedule(&db,"A","pack:p/missing",0,RF_OWNED));
  assert(rf_asset_next(&db,now,&work) && work.kind==RF_OWNED);
  int reasons[]={404,503,403,RF_IMAGE_WRITE,413,RF_IMAGE_DECODE,422};
  int delays[]={300,300,300,300,600,900,0};
  for (int i=0;i<7;++i) {
    assert(rf_asset_fail(&db,&work,now,reasons[i]) && rf_assets_init(&db));
    assert(rf_asset_schedule(&db,"A","pack:p/missing",0,RF_OWNED));
    now+=delays[i];
    assert(!rf_asset_next(&db,now-1,&work));
    if (delays[i]) assert(rf_asset_next(&db,now,&work));
  }
  assert(!rf_asset_next(&db,now+86400,&work));
  assert(rf_chat_counts(&db,now,&counts) && counts.packs.unavailable==1 && !counts.packs.deferred);
  assert(rf_asset_schedule(&db,"A","pack:p/replacement",0,RF_OWNED));
  assert(rf_asset_next(&db,now,&work) && !strcmp(work.event,"pack:p/replacement"));
  rf_store_close(&db);
}

static int64_t scalar(const char *sql)
{
  sqlite3_stmt *s=NULL;
  assert(sqlite3_prepare_v2(db.db,sql,-1,&s,NULL)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW);
  int64_t result=sqlite3_column_int64(s,0);
  sqlite3_finalize(s);
  return result;
}

static void thumbnails(void)
{
  int64_t now=time(NULL), stamp=now-60*86400+1;
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_assets_init(&db));
  photo("$pair",stamp,1);
  put("$pair",RF_ORIGINAL,1);
  /* Existing bytes must become indexed local work, not a new download. */
  assert(!sqlite3_exec(db.db,"DROP TRIGGER thumbnail_queue; DROP TRIGGER thumbnail_drop; DROP TABLE noc_thumbnails",NULL,NULL,NULL));
  assert(rf_assets_init(&db) && rf_assets_init(&db));
  size_t n=0;
  int64_t ticket=0;
  char *data=rf_thumbnail_next(&db,&ticket,&n);
  assert(data && ticket && n==4 && !memcmp(data,bytes,n));
  free(data);
  assert(rf_thumbnail_finish(&db,ticket,"sm",2,10));
  assert(!rf_thumbnail_next(&db,&ticket,&n));
  assert(scalar("SELECT total FROM noc_usage WHERE kind=1")==6);
  assert(rf_asset_schedule_photo(&db,"A","$pair",stamp,now));
  assert(scalar("SELECT total FROM noc_usage WHERE kind=5")==6);
  assert(rf_assets_age_photos(&db,now,1));
  int64_t grant=rf_asset_photo_acquire(&db,&key);
  assert(grant && !rf_thumbnail_read(&db,&key,grant+1,9,&n,&ticket));
  data=rf_thumbnail_read(&db,&key,grant,9,&n,&ticket);
  assert(data && n==2 && !memcmp(data,"sm",2));
  free(data);
  put("oldest",RF_ORIGINAL,2);
  put("second",RF_ORIGINAL,3);
  assert(rf_assets_age_photos(&db,now+1,12));
  assert(!hit("oldest",10) && hit("$pair",10));
  assert(scalar("SELECT total FROM noc_usage WHERE kind=1")==10);
  assert(scalar("SELECT count(*) FROM noc_thumbnails WHERE body IS NOT NULL")==1);
  /* Reading the preview updates the same LRU. Evict the pair in one trim. */
  assert(hit("second",11));
  put("new",RF_ORIGINAL,12);
  assert(!hit("$pair",13) && !scalar("SELECT count(*) FROM noc_thumbnails WHERE body IS NOT NULL"));
  assert(!rf_thumbnail_finish(&db,ticket,"late",4,10));
  assert(rf_assets_clear(&db));
  put("$pair",RF_ORIGINAL,1);
  data=rf_thumbnail_next(&db,&ticket,&n); assert(data); free(data);
  put("$pair",RF_ORIGINAL,2);
  assert(!rf_thumbnail_finish(&db,ticket,"stale",5,10));
  data=rf_thumbnail_next(&db,&ticket,&n); assert(data); free(data);
  assert(rf_thumbnail_finish(&db,ticket,"ok",2,10));
  assert(!sqlite3_exec(db.db,"BEGIN; DELETE FROM noc_assets; ROLLBACK",NULL,NULL,NULL));
  assert(scalar("SELECT count(*) FROM noc_thumbnails WHERE body IS NOT NULL")==1);
  /* Two grants can refer to the same immutable payload. */
  photo("$shared",stamp,1);
  assert(rf_asset_schedule(&db,"A","$shared",-1,RF_ORIGINAL));
  assert(!sqlite3_exec(db.db,"UPDATE noc_assets SET content=(SELECT content FROM noc_assets WHERE event='$pair'),size=6 WHERE event='$shared'",NULL,NULL,NULL));
  photo("$pair",stamp,0);
  assert(!rf_thumbnail_read(&db,&key,grant,0,&n,&ticket));
  assert(scalar("SELECT count(*) FROM noc_thumbnails WHERE body IS NOT NULL")==1);
  photo("$shared",stamp,0);
  assert(!scalar("SELECT count(*) FROM noc_thumbnails"));
  photo("$pair",stamp,1);
  put("$pair",RF_ORIGINAL,3);
  data=rf_thumbnail_next(&db,&ticket,&n); assert(data); free(data);
  assert(rf_thumbnail_finish(&db,ticket,"ok",2,10));
  assert(rf_assets_clear(&db) && !scalar("SELECT count(*) FROM noc_thumbnails"));
  assert(!scalar("SELECT total FROM noc_usage WHERE kind=1"));
  /* Combined bytes must be charged on initial save as well as migration.
   * A failed optional write rolls back the pair and saves just the photo. */
  grant=rf_asset_photo_acquire(&db,&key);
  const unsigned char thumb[]={1,2,3};
  assert(rf_asset_photo_prepared(&db,&key,bytes,4,4,10,grant,thumb,sizeof thumb));
  assert(scalar("SELECT total FROM noc_usage WHERE kind=1")==7);
  assert(!sqlite3_exec(db.db,"UPDATE noc_thumbnails SET version=0",NULL,NULL,NULL));
  assert(!rf_thumbnail_read(&db,&key,grant,5,&n,&ticket));
  data=rf_thumbnail_next(&db,&ticket,&n); assert(data); free(data);
  assert(rf_thumbnail_finish(&db,ticket,"v",1,10));
  assert(scalar("SELECT total FROM noc_usage WHERE kind=1")==5);
  assert(!sqlite3_exec(db.db,"CREATE TRIGGER fail_preview BEFORE UPDATE OF body ON noc_thumbnails "
    "BEGIN SELECT RAISE(ABORT,'no space'); END",NULL,NULL,NULL));
  assert(rf_asset_photo_prepared(&db,&key,bytes,4,5,10,grant,thumb,sizeof thumb));
  assert(!rf_thumbnail_read(&db,&key,grant,0,&n,&ticket) && hit("$pair",6));
  assert(scalar("SELECT total FROM noc_usage WHERE kind=1")==4);
  assert(scalar("SELECT count(*) FROM noc_bytes")==1);
  rf_store_close(&db);
}

// @relation(RF-SWT-HELM-IMG-002, scope=line, role=Test)
static void variants(void)
{
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_assets_init(&db));
  RFAsset art={.room="",.event="rca_cover",.part=RF_ART_PART,.kind=RF_VISUAL};
  assert(rf_asset_save(&db,&art,bytes,4,10,20));
  assert(scalar("SELECT count(*) FROM noc_variants WHERE version=0")==1);
  int64_t ticket=scalar("SELECT id FROM noc_variants");
  assert(rf_variant_finish(&db,ticket,"small",5));
  assert(scalar("SELECT total FROM noc_usage WHERE kind=0")==9);
  assert(!rf_variant_finish(&db,ticket,"late",4));
  assert(rf_asset_save(&db,&art,bytes,4,11,20));
  assert(!rf_variant_finish(&db,ticket,"old",3));
  assert(scalar("SELECT total FROM noc_usage WHERE kind=0")==4);
  assert(scalar("SELECT count(*) FROM noc_variants")==1);
  assert(rf_variant_finish(&db,scalar("SELECT id FROM noc_variants"),NULL,0));
  assert(scalar("SELECT total FROM noc_usage WHERE kind=0")==4);
  assert(rf_assets_clear(&db) && !scalar("SELECT count(*) FROM noc_variants"));
  rf_store_close(&db);
}

int main(void)
{
  variants();
  thumbnails();
  display_upgrade();
  download_priority();
  recent_photos();
  assert(RF_ORIGINAL_BYTES == 2147483648LL && RF_VISUAL_BYTES == 536870912LL);
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK && rf_assets_init(&db));
  put("owned", RF_OWNED, 1);
  put("file", RF_ORIGINAL, 2);
  put("first", RF_VISUAL, 3);
  put("second", RF_VISUAL, 4);
  assert(hit("first", 5));
  put("third", RF_VISUAL, 6);
  assert(hit("first", 7) && !hit("second", 7) && hit("third", 7));
  assert(hit("file", 7) && hit("owned", 7));
  strcpy(key.room, "B");
  assert(!hit("owned", 7));
  strcpy(key.room, "A");
  assert(rf_assets_clear(&db));
  assert(!hit("file", 9) && !hit("first", 9) && hit("owned", 9));
  RFAsset work;
  assert(!rf_asset_next(&db, 10, &work));
  assert(rf_asset_schedule(&db, "A", "$sticker", -1, RF_VISUAL));
  assert(rf_asset_next(&db, 10, &work) && !strcmp(work.event, "$sticker"));
  assert(rf_asset_defer(&db, &work, 40));
  assert(!rf_asset_next(&db, 11, &work) && rf_asset_next(&db, 40, &work));
  put("$sticker", RF_VISUAL, 41);
  assert(rf_asset_schedule(&db, "A", "$sticker", -1, RF_VISUAL));
  assert(!rf_asset_next(&db, 42, &work));
  assert(rf_asset_schedule(&db, "A", "$sticker", -1, RF_OWNED));
  assert(rf_assets_clear(&db) && hit("$sticker", 43));
  /* Multiple authorized LINE rooms must not multiply pack storage. */
  assert(sqlite3_exec(db.db,
    "INSERT INTO noc_targets VALUES(1,'A','line','one',1),(1,'B','line','one',1),(1,'C','line','two',1)",
    NULL, NULL, NULL) == SQLITE_OK);
  key.part = 0;
  put("pack:p/x", RF_OWNED, 50);
  assert(rf_asset_schedule(&db, "B", "pack:p/x", 0, RF_OWNED));
  assert(rf_asset_schedule(&db, "C", "pack:p/x", 0, RF_OWNED));
  strcpy(key.room, "B");
  assert(rf_asset_share(&db, &key) && hit("pack:p/x", 51));
  strcpy(key.room, "C");
  assert(!rf_asset_share(&db, &key) && !hit("pack:p/x", 51));
  assert(sqlite3_exec(db.db, "DELETE FROM noc_assets WHERE room='A'", NULL, NULL, NULL) == SQLITE_OK);
  strcpy(key.room, "B");
  assert(hit("pack:p/x", 52));
  /* A REC publication is a manifest, not a request to refill evictions. */
  assert(sqlite3_exec(db.db,"CREATE TEMP TABLE rec_art_stage(id TEXT PRIMARY KEY);"
    "INSERT INTO rec_art_stage VALUES('rca_a'),('rca_b')",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_art_publish(db.db)==SQLITE_OK);
  assert(rf_asset_next(&db,60,&work) && !strcmp(work.room,"C"));
  assert(rf_asset_defer(&db,&work,120) && !rf_asset_next(&db,60,&work));
  assert(rf_art_next(&db,60,&work) && work.kind==RF_VISUAL && work.part==RF_ART_PART);
  assert(rf_asset_defer(&db,&work,100));
  RFAsset retry=work;
  assert(rf_art_next(&db,60,&work) && strcmp(retry.event,work.event));
  assert(rf_asset_save(&db,&work,bytes,4,61,10));
  put("chat1", RF_VISUAL, 62);
  put("chat2", RF_VISUAL, 63);
  RFArtworkCounts counts;
  assert(rf_art_publish(db.db)==SQLITE_OK && rf_art_counts(&db,&counts));
  assert(!counts.cached && !counts.pending && counts.deferred==1);
  RFChatAssetCounts chat;
  assert(rf_chat_counts(&db, 99, &chat) && !chat.received.deferred && !chat.received.pending);
  assert(!rf_art_next(&db,99,&work) && rf_art_next(&db,100,&work) && !strcmp(retry.event,work.event));
  assert(sqlite3_exec(db.db,"DELETE FROM rec_art_stage;INSERT INTO rec_art_stage VALUES('rca_new')",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_art_publish(db.db)==SQLITE_OK && rf_art_counts(&db,&counts));
  assert(!counts.deferred && counts.pending==1 && rf_art_next(&db,100,&work) && !strcmp(work.event,"rca_new"));
  assert(hit("chat2",101));
  rf_store_close(&db);
  puts("assets-test ok");
}
