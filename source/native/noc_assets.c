#include "noc_assets.h"
#include "noc_media.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

_Static_assert(RF_ORIGINAL == 1 && RF_RECENT_PHOTO == 5, "Photo storage identifiers");
enum { PHOTO_WINDOW = 60 * 86400 };
static int photo_upgrade(RFStore *db);
static int thumbnail_upgrade(RFStore *db);
static int variant_upgrade(RFStore *db);

/* Separate the payload so touching LRU metadata never rewrites a large blob.
 * A zero-sized, unscheduled row remembers eviction: replaying a history page
 * must not continuously download the least recently used artwork again. */
int rf_assets_upgrade(RFStore *db)
{
  int rc = sqlite3_exec(db->db,
    "CREATE TABLE IF NOT EXISTS noc_assets(id INTEGER PRIMARY KEY,room TEXT NOT NULL,"
    "event TEXT NOT NULL,part INTEGER NOT NULL,kind INTEGER NOT NULL,due INTEGER NOT NULL DEFAULT 0,"
    "used INTEGER NOT NULL DEFAULT 0,size INTEGER NOT NULL DEFAULT 0,content INTEGER,UNIQUE(room,event,part));"
    "CREATE INDEX IF NOT EXISTS asset_content ON noc_assets(content) WHERE content IS NOT NULL;"
    "CREATE INDEX IF NOT EXISTS asset_owned ON noc_assets(event,part) WHERE kind=2 AND size>0;"
    "CREATE INDEX IF NOT EXISTS asset_media_work ON noc_assets(part,due) WHERE part=-4 AND due>=0;"
    "CREATE INDEX IF NOT EXISTS asset_chat_work ON noc_assets(kind,due) WHERE part<>-4 AND due>=0;"
    "CREATE INDEX IF NOT EXISTS asset_chat_ready ON noc_assets(kind) WHERE part<>-4 AND size>0 AND due=-1;"
    "CREATE INDEX IF NOT EXISTS asset_chat_missing ON noc_assets(kind) WHERE part<>-4 AND due=-2;"
    "CREATE INDEX IF NOT EXISTS asset_lru ON noc_assets(kind,used) WHERE size>0;"
    "CREATE TABLE IF NOT EXISTS noc_bytes(id INTEGER PRIMARY KEY,body BLOB NOT NULL);"
    "CREATE TABLE IF NOT EXISTS noc_photo_sources("
    "generation INTEGER PRIMARY KEY AUTOINCREMENT,asset INTEGER NOT NULL UNIQUE);"
    "CREATE TRIGGER IF NOT EXISTS photo_source_drop AFTER DELETE ON noc_assets WHEN old.part=-1 BEGIN "
    "DELETE FROM noc_photo_sources WHERE asset=old.id; END;"
    "CREATE TABLE IF NOT EXISTS noc_usage(kind INTEGER PRIMARY KEY,total INTEGER NOT NULL);"
    "INSERT OR IGNORE INTO noc_usage VALUES(0,0),(1,0),(2,0),(5,0);"
    "CREATE TRIGGER IF NOT EXISTS asset_size AFTER UPDATE OF size,kind ON noc_assets BEGIN "
    "UPDATE noc_usage SET total=total-old.size WHERE kind=old.kind;"
    "UPDATE noc_usage SET total=total+new.size WHERE kind=new.kind; END;"
    "CREATE TRIGGER IF NOT EXISTS asset_replace AFTER UPDATE OF content ON noc_assets "
    "WHEN old.content IS NOT NULL BEGIN DELETE FROM noc_bytes WHERE id=old.content "
    "AND NOT EXISTS(SELECT 1 FROM noc_assets WHERE content=old.content); END;"
    "CREATE TRIGGER IF NOT EXISTS media_changed AFTER UPDATE ON entry_meta "
    "WHEN new.module=1 AND (new.redacted OR new.media_available!=old.media_available "
    "OR new.media_kind!=old.media_kind OR new.parts!=old.parts) BEGIN "
    "DELETE FROM noc_assets WHERE room=old.thread AND event=old.id; END;"
    "CREATE TRIGGER IF NOT EXISTS asset_drop AFTER DELETE ON noc_assets BEGIN "
    "UPDATE noc_usage SET total=total-old.size WHERE kind=old.kind;"
    "DELETE FROM noc_bytes WHERE id=old.content AND NOT EXISTS(SELECT 1 FROM noc_assets "
    "WHERE content=old.content); END;", NULL, NULL, NULL);
  if (rc == SQLITE_OK) rc = photo_upgrade(db);
  if (rc == SQLITE_OK) rc = thumbnail_upgrade(db);
  if (rc == SQLITE_OK) rc = variant_upgrade(db);
  if (rc != SQLITE_OK || sqlite3_table_column_metadata(db->db, NULL, "noc_assets", "failures",
      NULL, NULL, NULL, NULL, NULL) == SQLITE_OK) return rc;
  /* Previous clients accepted a header alone, even for a 12 MP original.
   * Queue local checks without reading or discarding blobs at startup. Give
   * previously deferred downloads one immediate try at the new rendition. */
  rc = rf_store_begin(db);
  if (rc != SQLITE_OK) return rc;
  rc = sqlite3_exec(db->db,
    "ALTER TABLE noc_assets ADD COLUMN failures INTEGER NOT NULL DEFAULT 0;"
    "ALTER TABLE noc_assets ADD COLUMN issue INTEGER NOT NULL DEFAULT 0;"
    "DROP INDEX IF EXISTS asset_chat_cached;"
    "UPDATE noc_assets SET due=0 WHERE (kind=5 AND size>0) OR "
    "(part<>-4 AND kind IN (0,2,5) AND due>0)", NULL, NULL, NULL);
  if (rc == SQLITE_OK) rc = rf_store_commit(db);
  if (rc != SQLITE_OK && !sqlite3_get_autocommit(db->db)) (void)rf_store_rollback(db);
  return rc;
}

static int bind(sqlite3_stmt *s, const char *room, const char *event, int part)
{
  return sqlite3_bind_text(s, 1, room, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_text(s, 2, event, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_int(s, 3, part) == SQLITE_OK;
}

int rf_asset_schedule(RFStore *db, const char *room, const char *event, int part, int kind)
{
  if (!room || !event || strlen(room) >= RF_ID_SIZE || strlen(event) >= sizeof ((RFAsset *)0)->event)
    return 0;
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db,
    "INSERT INTO noc_assets(room,event,part,kind) VALUES(?1,?2,?3,?4) "
    "ON CONFLICT(room,event,part) DO UPDATE SET kind=2,due=CASE WHEN size=0 THEN 0 ELSE -1 END "
    "WHERE excluded.kind=2 AND kind<2", -1, &s, NULL) == SQLITE_OK &&
    bind(s, room, event, part) && sqlite3_bind_int(s, 4, kind) == SQLITE_OK &&
    sqlite3_step(s) == SQLITE_DONE;
  sqlite3_finalize(s);
  return ok;
}

/* Promote a pre-upgrade original in place. Replays must preserve both
 * deferred retries and the unscheduled marker left by a media clear. */
#define PHOTO_INSERT "INSERT INTO noc_assets(room,event,part,kind,recent_until) "
#define PHOTO_PROMOTE "ON CONFLICT(room,event,part) DO UPDATE SET kind=5,recent_until=excluded.recent_until," \
  "due=CASE WHEN kind=1 AND size=0 THEN 0 ELSE due END " \
  "WHERE kind=1 OR (kind=5 AND recent_until!=excluded.recent_until)"

int rf_asset_schedule_photo(RFStore *db, const char *room, const char *event, int64_t stamp, int64_t now)
{
  /* Round a fractional second up so a photo never expires early. */
  if (stamp > 100000000000LL) stamp = stamp / 1000 + (stamp % 1000 != 0);
  int64_t until = stamp + PHOTO_WINDOW;
  if (stamp <= 0 || until <= now) return 1;
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db, PHOTO_INSERT "VALUES(?1,?2,?3,5,?4) " PHOTO_PROMOTE,
    -1, &s, NULL) == SQLITE_OK &&
    bind(s, room, event, -1) && sqlite3_bind_int64(s, 4, until) == SQLITE_OK &&
    sqlite3_step(s) == SQLITE_DONE;
  sqlite3_finalize(s);
  return ok;
}

static int photo_upgrade(RFStore *db)
{
  /* Install the cutoff and seed existing conversations atomically, once.
   * No history replay, payload copies or per-poll history scans. */
  if (sqlite3_table_column_metadata(db->db, NULL, "noc_assets", "recent_until",
      NULL, NULL, NULL, NULL, NULL) == SQLITE_OK) return SQLITE_OK;
  int rc = rf_store_begin(db);
  if (rc != SQLITE_OK) return rc;
  sqlite3_stmt *s = NULL;
  rc = sqlite3_exec(db->db,
    "ALTER TABLE noc_assets ADD COLUMN recent_until INTEGER NOT NULL DEFAULT 0;"
    "CREATE INDEX asset_photo_expiry ON noc_assets(recent_until) WHERE kind=5;",
    NULL, NULL, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_prepare_v2(db->db, PHOTO_INSERT
    "SELECT m.thread,m.id,-1,5,?1+CASE WHEN e.time>100000000000 THEN (e.time+999)/1000 ELSE e.time END AS cutoff "
    "FROM entry_meta m JOIN entries e USING(module,thread,id) "
    "WHERE m.module=1 AND NOT m.redacted AND m.media_available AND m.media_kind='image' "
    "AND m.id GLOB '$*' AND length(CAST(m.id AS BLOB))<512 AND cutoff>?2 " PHOTO_PROMOTE, -1, &s, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(s, 1, PHOTO_WINDOW);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(s, 2, time(NULL));
  if (rc == SQLITE_OK) rc = sqlite3_step(s);
  sqlite3_finalize(s);
  if (rc == SQLITE_DONE) rc = rf_store_commit(db);
  if (rc != SQLITE_OK && !sqlite3_get_autocommit(db->db)) (void)rf_store_rollback(db);
  return rc;
}

int rf_asset_kind(RFStore *db, const RFAsset *key)
{
  sqlite3_stmt *s = NULL;
  int kind = key->part < 0 ? RF_ORIGINAL : RF_VISUAL;
  if (sqlite3_prepare_v2(db->db, "SELECT kind FROM noc_assets WHERE room=?1 AND event=?2 AND part=?3",
      -1, &s, NULL) == SQLITE_OK && bind(s, key->room, key->event, key->part) &&
      sqlite3_step(s) == SQLITE_ROW) kind = sqlite3_column_int(s, 0);
  sqlite3_finalize(s);
  return kind;
}

#define PHOTO_VISIBLE "NOT m.redacted AND m.media_available AND m.media_kind IN ('image','sticker')"
#define PHOTO_SOURCE "SELECT s.generation FROM noc_photo_sources s JOIN noc_assets a ON a.id=s.asset " \
  "JOIN entry_meta m ON m.module=1 AND m.thread=a.room AND m.id=a.event " \
  "JOIN entries e ON (e.module,e.thread,e.id)=(m.module,m.thread,m.id) WHERE " PHOTO_VISIBLE

int rf_asset_photo_allowed(RFStore *db, const char *room, const char *event)
{
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db,
    "SELECT 1 FROM entries JOIN entry_meta m USING(module,thread,id) WHERE module=1 AND thread=?1 "
    "AND id=?2 AND " PHOTO_VISIBLE,
    -1, &s, NULL) == SQLITE_OK && sqlite3_bind_text(s, 1, room, -1, SQLITE_STATIC) == SQLITE_OK &&
    sqlite3_bind_text(s, 2, event, -1, SQLITE_STATIC) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW;
  sqlite3_finalize(s);
  return ok;
}

static int64_t photo_generation(RFStore *db, const RFAsset *key)
{
  sqlite3_stmt *s = NULL;
  int64_t source = 0;
  if (sqlite3_prepare_v2(db->db, PHOTO_SOURCE " AND a.room=?1 AND a.event=?2 AND a.part=?3",
      -1, &s, NULL) == SQLITE_OK && bind(s, key->room, key->event, key->part) && sqlite3_step(s) == SQLITE_ROW)
    source = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return source;
}

int64_t rf_asset_photo_acquire(RFStore *db, const RFAsset *key)
{
  if (key->part != -1) return 0;
  int64_t existing = photo_generation(db, key);
  if (existing) return existing;
  if (rf_store_begin(db) != SQLITE_OK) return 0;
  /* Anchor the generation in the existing asset lifecycle without adding a
   * background fetch on a cache miss. A failed foreground request can also
   * carry a generation, so a failure cannot survive reauthorization. */
  static const char *const steps[] = {
    "INSERT INTO noc_assets(room,event,part,kind,due) VALUES(?1,?2,?3,1,-1) "
    "ON CONFLICT(room,event,part) DO NOTHING",
    "INSERT INTO noc_photo_sources(asset) SELECT id FROM noc_assets WHERE room=?1 AND event=?2 "
    "AND part=?3 AND NOT EXISTS(SELECT 1 FROM noc_photo_sources WHERE asset=noc_assets.id)",
  };
  sqlite3_stmt *s = NULL;
  int ok = rf_asset_photo_allowed(db, key->room, key->event);
  for (size_t i = 0; ok && i < sizeof steps / sizeof *steps; ++i) {
    ok = sqlite3_prepare_v2(db->db, steps[i], -1, &s, NULL) == SQLITE_OK &&
      bind(s, key->room, key->event, key->part) && sqlite3_step(s) == SQLITE_DONE;
    sqlite3_finalize(s);
    s = NULL;
  }
  int64_t result = ok ? photo_generation(db, key) : 0;
  if (result && rf_store_commit(db) == SQLITE_OK) return result;
  (void)rf_store_rollback(db);
  return 0;
}

uint64_t rf_asset_photos_live(RFStore *db, const int64_t *sources, size_t count)
{
  if (!count || count > 64) return 0;
  /* Query only the bounded set of resident/ready generations, in one
   * statement. Never enumerate the application's on-disk asset cache. */
  const char prefix[] = PHOTO_SOURCE " AND s.generation IN (";
  char query[sizeof prefix + 2 * 64];
  memcpy(query, prefix, sizeof prefix - 1);
  size_t n = sizeof prefix - 1;
  for (size_t i = 0; i < count; ++i) {
    query[n++] = '?';
    query[n++] = i + 1 < count ? ',' : ')';
  }
  query[n] = 0;
  sqlite3_stmt *s = NULL;
  int rc = sqlite3_prepare_v2(db->db, query, -1, &s, NULL);
  for (size_t i = 0; rc == SQLITE_OK && i < count; ++i)
    rc = sqlite3_bind_int64(s, (int)i + 1, sources[i]);
  uint64_t live = 0;
  if (rc == SQLITE_OK) while ((rc = sqlite3_step(s)) == SQLITE_ROW) {
    int64_t source = sqlite3_column_int64(s, 0);
    for (size_t i = 0; i < count; ++i)
      if (sources[i] == source) live |= UINT64_C(1) << i;
  }
  sqlite3_finalize(s);
  return rc == SQLITE_DONE ? live : 0;
}

/* Require an independently authorized manifest in both rooms. Only the
 * compressed payload is shared, never the room's access or send targets. */
int rf_asset_share(RFStore *db, const RFAsset *key)
{
  if (key->kind != RF_OWNED || strncmp(key->event, "pack:", 5)) return 0;
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db,
    "WITH src AS (SELECT a.content,a.size FROM noc_assets a "
    "JOIN noc_targets t ON t.module=1 AND t.id=a.room "
    "JOIN noc_targets r ON r.module=1 AND r.id=?1 AND r.provider=t.provider AND r.account=t.account "
    "WHERE a.event=?2 AND a.part=?3 AND a.kind=2 AND a.size>0 AND t.account!='' LIMIT 1) "
    "UPDATE noc_assets SET (content,size)=(SELECT content,size FROM src),due=-1,failures=0,issue=0 "
    "WHERE room=?1 AND event=?2 AND part=?3 AND kind=2 AND size=0 AND EXISTS(SELECT 1 FROM src)",
    -1, &s, NULL) == SQLITE_OK && bind(s, key->room, key->event, key->part) &&
    sqlite3_step(s) == SQLITE_DONE && sqlite3_changes(db->db) == 1;
  sqlite3_finalize(s);
  return ok;
}

_Static_assert(RF_ART_PART == -4 && RF_VISUAL == 0, "REC artwork storage identifiers");

int rf_art_publish(sqlite3 *db)
{
  /* Only a complete, validated catalog retires old IDs. Retain existing
   * rows verbatim, including retry deadlines and empty eviction markers. */
  return sqlite3_exec(db,
    "DELETE FROM noc_assets WHERE room='' AND part=-4 AND event NOT IN (SELECT id FROM " RF_ART_STAGE ");"
    "INSERT OR IGNORE INTO noc_assets(room,event,part,kind) SELECT '',id,-4,0 FROM " RF_ART_STAGE,
    NULL, NULL, NULL);
}

int rf_art_due(RFStore *db, const RFAsset *key, int64_t *due)
{
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db, "SELECT due FROM noc_assets WHERE room=?1 AND event=?2 AND part=?3",
    -1, &s, NULL) == SQLITE_OK && bind(s, key->room, key->event, key->part) && sqlite3_step(s) == SQLITE_ROW;
  if (ok) *due = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return ok;
}

int rf_art_counts(RFStore *db, RFArtworkCounts *counts)
{
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db,
    "SELECT sum(size>0),sum(due=0),sum(due>0) FROM noc_assets WHERE room='' AND part=-4",
    -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW;
  if (ok) *counts = (RFArtworkCounts){sqlite3_column_int(s,0),sqlite3_column_int(s,1),sqlite3_column_int(s,2),0};
  sqlite3_finalize(s);
  return ok;
}

/* Poll only the small covering indexes. Exclude REC, manifests and empty
 * eviction markers. A retry whose deadline has arrived is pending again. */
int rf_chat_counts(RFStore *db, int64_t now, RFChatAssetCounts *counts)
{
  RFChatAssetCounts result = {0};
  sqlite3_stmt *s = NULL;
  int rc = sqlite3_prepare_v2(db->db,
    "SELECT kind,count(*),0,0,0 FROM noc_assets WHERE part<>-4 AND size>0 AND due=-1 GROUP BY kind "
    "UNION ALL SELECT kind,0,0,0,count(*) FROM noc_assets WHERE part<>-4 AND due=-2 GROUP BY kind "
    "UNION ALL SELECT kind,0,sum(due<=?1),sum(due>?1),0 FROM noc_assets "
    "WHERE part<>-4 AND due>=0 GROUP BY kind", -1, &s, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(s, 1, now);
  if (rc == SQLITE_OK) while ((rc = sqlite3_step(s)) == SQLITE_ROW) {
    int kind = sqlite3_column_int(s, 0);
    RFArtworkCounts *row = kind == RF_RECENT_PHOTO ? &result.photos :
      kind == RF_VISUAL ? &result.received : kind == RF_OWNED ? &result.packs : NULL;
    if (!row) continue;
    row->cached += sqlite3_column_int(s, 1);
    row->pending += sqlite3_column_int(s, 2);
    row->deferred += sqlite3_column_int(s, 3);
    row->unavailable += sqlite3_column_int(s, 4);
  }
  sqlite3_finalize(s);
  if (rc == SQLITE_DONE) *counts = result;
  return rc == SQLITE_DONE;
}

/* One indexed queue head per class, including already-due retries. A sort
 * over thousands of pack assets on every download would be quadratic. */
_Static_assert(RF_CATALOG == 3 && RF_PACK == 4 && RF_OWNED == 2, "Pack storage identifiers");
#define NEXT_CHAT(k) "(SELECT id FROM noc_assets WHERE kind=" #k " AND part<>-4 " \
  "AND due>=0 AND due<=?1 ORDER BY due,id LIMIT 1)"

static int asset_next(RFStore *db, int64_t now, RFAsset *out, int media)
{
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db, media ?
    "SELECT room,event,part,kind FROM noc_assets WHERE part=-4 AND due>=0 AND due<=?1 ORDER BY due,id LIMIT 1" :
    /* Recent photos, received artwork, catalog/manifest discovery, owned packs. */
    "SELECT room,event,part,kind,size>0 AND due=0 FROM noc_assets WHERE id=coalesce("
    NEXT_CHAT(5) "," NEXT_CHAT(0) "," NEXT_CHAT(3) "," NEXT_CHAT(4) "," NEXT_CHAT(2) ","
    "(SELECT id FROM noc_assets WHERE kind=1 AND part=-1 AND due>=0 AND due<=?1 "
    "AND (event GLOB 'podart:*' OR event GLOB 'rec:*') ORDER BY due,id LIMIT 1))",
    -1, &s, NULL) == SQLITE_OK && sqlite3_bind_int64(s, 1, now) == SQLITE_OK &&
    sqlite3_step(s) == SQLITE_ROW;
  if (ok) {
    const char *room = (const char *)sqlite3_column_text(s, 0);
    const char *event = (const char *)sqlite3_column_text(s, 1);
    ok = room && event && strlen(room) < sizeof out->room && strlen(event) < sizeof out->event;
    if (ok) {
      strcpy(out->room, room); strcpy(out->event, event);
      out->part = sqlite3_column_int(s, 2); out->kind = sqlite3_column_int(s, 3);
      out->check_cached = !media && sqlite3_column_int(s, 4);
    }
  }
  sqlite3_finalize(s);
  return ok;
}

int rf_asset_next(RFStore *db, int64_t now, RFAsset *out)
{ return rf_assets_age_photos(db, now, RF_ORIGINAL_BYTES) && asset_next(db, now, out, 0); }

int rf_art_next(RFStore *db, int64_t now, RFAsset *out)
{ return asset_next(db, now, out, 1); }

static int update(RFStore *db, const RFAsset *key, const char *sql, int64_t value)
{
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db, sql, -1, &s, NULL) == SQLITE_OK &&
    bind(s, key->room, key->event, key->part) && sqlite3_bind_int64(s, 4, value) == SQLITE_OK &&
    sqlite3_step(s) == SQLITE_DONE;
  sqlite3_finalize(s);
  return ok;
}

int rf_asset_defer(RFStore *db, const RFAsset *key, int64_t until)
{
  return update(db, key, "UPDATE noc_assets SET due=?4 WHERE room=?1 AND event=?2 AND part=?3", until);
}

/* As in REC, only failures attributable to this image spend its budget.
 * due=-2 retires the identity; -1 is still an ordinary unscheduled row. */
int rf_asset_fail(RFStore *db, const RFAsset *key, int64_t now, int issue)
{
  int image = issue == 404 || issue == 413 || issue == 422 || issue == RF_IMAGE_DECODE;
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db,
    "UPDATE noc_assets SET issue=?5,failures=failures+?6,due=CASE "
    "WHEN NOT ?6 THEN ?4+300 WHEN failures>=3 THEN -2 ELSE ?4+300*(failures+1) END "
    "WHERE room=?1 AND event=?2 AND part=?3 AND part<>-4 AND kind IN (0,1,2,5) AND due>=0",
    -1, &s, NULL) == SQLITE_OK && bind(s, key->room, key->event, key->part) &&
    sqlite3_bind_int64(s,4,now) == SQLITE_OK && sqlite3_bind_int(s,5,issue) == SQLITE_OK &&
    sqlite3_bind_int(s,6,image) == SQLITE_OK && sqlite3_step(s) == SQLITE_DONE;
  sqlite3_finalize(s);
  return ok;
}

static void asset_touch(RFStore *db, const RFAsset *key, int64_t now)
{
  (void)update(db,key,"UPDATE noc_assets SET used=?4 WHERE room=?1 AND event=?2 "
               "AND part=?3 AND kind IN (0,1,5) AND used!=?4",now);
}

char *rf_asset_read(RFStore *db, const RFAsset *key, int64_t now, size_t *size)
{
  sqlite3_stmt *s = NULL;
  char *result = NULL;
  *size = 0;
  if (sqlite3_prepare_v2(db->db, "SELECT body FROM noc_assets JOIN noc_bytes ON noc_bytes.id=content "
      "WHERE room=?1 AND event=?2 AND part=?3", -1, &s, NULL) == SQLITE_OK &&
      bind(s, key->room, key->event, key->part) && sqlite3_step(s) == SQLITE_ROW) {
    int n = sqlite3_column_bytes(s, 0);
    const void *data = sqlite3_column_blob(s, 0);
    if (data && n > 0 && (result = malloc((size_t)n))) {
      memcpy(result, data, (size_t)n); *size = (size_t)n;
    }
  }
  sqlite3_finalize(s);
  if (result && now) asset_touch(db,key,now);
  return result;
}

static int trim(RFStore *db, int kind, int64_t limit)
{
  if (kind == RF_OWNED || kind == RF_RECENT_PHOTO) return 1;
  sqlite3_stmt *s = NULL;
  int ok = sqlite3_prepare_v2(db->db, "SELECT total FROM noc_usage WHERE kind=?1", -1, &s, NULL) == SQLITE_OK &&
    sqlite3_bind_int(s, 1, kind) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW;
  int64_t total = ok ? sqlite3_column_int64(s, 0) : 0;
  sqlite3_finalize(s);
  if (!ok || total <= limit) return ok;
  /* Evict down to 90% without scanning unrelated payloads. */
  s = NULL;
  ok = sqlite3_prepare_v2(db->db,
    "UPDATE noc_assets SET size=0,content=NULL WHERE id IN (SELECT id FROM noc_assets "
    "WHERE kind=?1 AND size>0 ORDER BY used,id LIMIT ?2)", -1, &s, NULL) == SQLITE_OK &&
    sqlite3_bind_int(s, 1, kind) == SQLITE_OK;
  sqlite3_stmt *oldest = NULL;
  ok = ok && sqlite3_prepare_v2(db->db, "SELECT size FROM noc_assets WHERE kind=?1 AND size>0 "
    "ORDER BY used,id LIMIT 16", -1, &oldest, NULL) == SQLITE_OK &&
    sqlite3_bind_int(oldest, 1, kind) == SQLITE_OK;
  int64_t target = limit - limit / 10;
  while (ok && total > target) {
    int count = 0;
    while (total > target && sqlite3_step(oldest) == SQLITE_ROW) {
      total -= sqlite3_column_int64(oldest, 0);
      ++count;
    }
    if (!count || sqlite3_reset(oldest) != SQLITE_OK) { ok = 0; break; }
    ok = sqlite3_bind_int(s, 2, count) == SQLITE_OK && sqlite3_step(s) == SQLITE_DONE &&
      sqlite3_changes(db->db) == count && sqlite3_reset(s) == SQLITE_OK;
  }
  sqlite3_finalize(oldest); sqlite3_finalize(s);
  return ok;
}

int rf_assets_age_photos(RFStore *db, int64_t now, int64_t historical_limit)
{
  /* Avoid a writer lock unless at least one deadline has passed. */
  sqlite3_stmt *s = NULL;
  int rc = sqlite3_prepare_v2(db->db,
    "SELECT 1 FROM noc_assets WHERE kind=5 AND recent_until<=?1 LIMIT 1", -1, &s, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(s, 1, now);
  if (rc == SQLITE_OK) rc = sqlite3_step(s);
  sqlite3_finalize(s);
  if (rc == SQLITE_DONE) return 1;
  if (rc != SQLITE_ROW || rf_store_begin(db) != SQLITE_OK) return 0;
  s = NULL;
  /* Transfer accounting via asset_size; retain the blob, generation and LRU
   * stamp. A pending download or retry becomes an on-demand miss. */
  int ok = sqlite3_prepare_v2(db->db,
    "UPDATE noc_assets SET kind=1,due=-1,recent_until=0 WHERE kind=5 AND recent_until<=?1",
    -1, &s, NULL) == SQLITE_OK && sqlite3_bind_int64(s, 1, now) == SQLITE_OK &&
    sqlite3_step(s) == SQLITE_DONE;
  sqlite3_finalize(s);
  if (ok && trim(db, RF_ORIGINAL, historical_limit) && rf_store_commit(db) == SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}

#include "noc_thumbnails.inc"
#include "image_store.inc"

static int asset_save(RFStore *db, const RFAsset *key, const char *bytes, size_t size,
                      int64_t now, int64_t limit, int64_t photo_source,
                      const unsigned char *thumbnail, size_t length)
{
  int recent = key->kind == RF_RECENT_PHOTO && photo_source;
  if (!bytes || !size || size > 16 * 1024 * 1024 || key->kind < 0 || (key->kind > RF_OWNED && !recent) ||
      length>RF_THUMB_MAX || (length && !thumbnail) ||
      (key->kind < RF_OWNED && (int64_t)(size+length) > limit) || rf_store_begin(db) != SQLITE_OK) return 0;
  sqlite3_stmt *s = NULL;
  int ok = (!photo_source || photo_generation(db, key) == photo_source) &&
    rf_asset_schedule(db, key->room, key->event, key->part, key->kind) &&
    sqlite3_prepare_v2(db->db, "INSERT INTO noc_bytes(body) VALUES(?1)", -1, &s, NULL) == SQLITE_OK &&
    sqlite3_bind_blob(s, 1, bytes, (int)size, SQLITE_STATIC) == SQLITE_OK && sqlite3_step(s) == SQLITE_DONE;
  sqlite3_finalize(s);
  ok = ok && update(db, key, "UPDATE noc_assets SET content=last_insert_rowid(),size=?4,due=-1,failures=0,issue=0 WHERE room=?1 AND event=?2 AND part=?3", (int64_t)(size+length)) &&
    (!thumbnail || thumbnail_put(db,0,thumbnail,length)) &&
    update(db, key, "UPDATE noc_assets SET used=?4 WHERE room=?1 AND event=?2 AND part=?3", now) &&
    trim(db, key->kind, limit);
  if (ok && rf_store_commit(db) == SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}

int rf_asset_save(RFStore *db, const RFAsset *key, const char *bytes, size_t size,
                  int64_t now, int64_t limit)
{ return asset_save(db, key, bytes, size, now, limit, 0, NULL, 0); }

int rf_asset_photo_save(RFStore *db, const RFAsset *key, const char *bytes, size_t size,
                        int64_t now, int64_t limit, int64_t source)
{ return source > 0 && key->part == -1 && asset_save(db, key, bytes, size, now, limit, source, NULL, 0); }

int rf_asset_photo_prepared(RFStore *db, const RFAsset *key, const char *bytes, size_t size,
                            int64_t now, int64_t limit, int64_t source,
                            const unsigned char *thumbnail, size_t length)
{
  if (source<=0 || key->part!=-1) return 0;
  if (thumbnail && asset_save(db,key,bytes,size,now,limit,source,thumbnail,length)) return 1;
  /* The optional derivative must never cost us the original. */
  return rf_asset_photo_save(db,key,bytes,size,now,limit,source);
}

int rf_assets_clear(RFStore *db)
{
  return sqlite3_exec(db->db, "UPDATE noc_assets SET size=0,content=NULL,due=-1,failures=0,issue=0 WHERE kind IN (0,1,5) AND size>0",
                      NULL, NULL, NULL) == SQLITE_OK;
}
