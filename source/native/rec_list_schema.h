/* Included by rec_sync.h. Small, rebuildable read index on the published
 * REC generation. Per-source buckets make exact counts independent of the
 * episode archive and the size of pending bulk read/played operations. */
#include "rec_podcast_policy.h"

/* Shared by incremental refresh and snapshot reconciliation. Don't touch
 * sorted keys or buckets for payload-only edits, including nullable stamps. */
#define REC_LIST_MERGE(where) "INSERT INTO rec_list_keys SELECT * FROM rec_list_input WHERE " where \
  " ON CONFLICT(id) DO UPDATE SET source=excluded.source,stamp=excluded.stamp,seen=excluded.seen," \
  "progress=excluded.progress,history=excluded.history WHERE " \
  "(source,stamp,seen,progress,history) IS NOT " \
  "(excluded.source,excluded.stamp,excluded.seen,excluded.progress,excluded.history);"
#define REC_LIST_AUTO "NOT EXISTS(SELECT 1 FROM rec_list_batch)"
#define REC_LIST_BACKFILLED "1"
#define REC_LIST_REFRESH(id,guard) "DELETE FROM rec_list_keys WHERE id=" id guard \
  " AND NOT EXISTS(SELECT 1 FROM rec_items WHERE stage=0 AND id=" id ");" \
  REC_LIST_MERGE("id=" id guard)
#define REC_LIST_CHANGED(table, columns) \
  "CREATE TRIGGER IF NOT EXISTS " table "_list_insert AFTER INSERT ON " table \
    " WHEN new.stage=0 AND " REC_LIST_AUTO " BEGIN " REC_LIST_REFRESH("new.id","") "END;" \
  "CREATE TRIGGER IF NOT EXISTS " table "_list_delete AFTER DELETE ON " table \
    " WHEN old.stage=0 AND " REC_LIST_AUTO " BEGIN " REC_LIST_REFRESH("old.id","") "END;" \
  "CREATE TRIGGER IF NOT EXISTS " table "_list_update AFTER UPDATE OF " columns " ON " table \
    " WHEN (old.stage=0 OR new.stage=0) AND " REC_LIST_AUTO " BEGIN " \
    REC_LIST_REFRESH("old.id"," AND old.stage=0 AND old.id IS NOT new.id") \
    REC_LIST_REFRESH("new.id","") "END;"
/* A pending edit cannot change any other key column. Only the two indexes
 * that depend on seen need maintenance. Resolve the latest remaining rowid,
 * not the value being removed or the (possibly stale) receipt. */
#define REC_PENDING_SEEN(id,read) "coalesce((SELECT desired FROM rec_pending WHERE id=" id \
  " ORDER BY rowid DESC LIMIT 1)," read ",0)"
#define REC_PENDING_REFRESH(id,guard) "UPDATE rec_list_keys SET seen=(SELECT " \
  REC_PENDING_SEEN("i.id","i.read") " FROM rec_items i WHERE i.stage=0 AND i.id=" id ") WHERE id=" id guard \
  " AND seen IS NOT (SELECT " REC_PENDING_SEEN("i.id","i.read") " FROM rec_items i WHERE i.stage=0 AND i.id=" id ");" \
  "UPDATE rec_list_pending_version SET version=version+1 WHERE changes()>0;" \
  REC_SEEN_CLOCKS("changes()>0 AND ","SELECT source FROM rec_list_keys WHERE id=" id)

static int rec_replace_list_triggers(RFStore *db)
{
  return sql(db,
    "DROP TRIGGER IF EXISTS rec_items_list_insert;DROP TRIGGER IF EXISTS rec_items_list_delete;"
    "DROP TRIGGER IF EXISTS rec_items_list_update;DROP TRIGGER IF EXISTS rec_podcasts_list_insert;"
    "DROP TRIGGER IF EXISTS rec_podcasts_list_delete;DROP TRIGGER IF EXISTS rec_podcasts_list_update;"
    "DROP TRIGGER IF EXISTS rec_pending_list_insert;DROP TRIGGER IF EXISTS rec_pending_list_delete;"
    "DROP TRIGGER IF EXISTS rec_pending_list_update;");
}
#define REC_BUCKET_KEY(row) "source=" row ".source AND seen=" row ".seen AND progress=" row ".progress" \
  " AND listened=(" row ".history>0)"
#define REC_BUCKET_ADD "INSERT INTO rec_list_totals VALUES(new.source,new.seen,new.progress,new.history>0,1) " \
  "ON CONFLICT(source,seen,progress,listened) DO UPDATE SET n=n+1;"
#define REC_BUCKET_REMOVE "UPDATE rec_list_totals SET n=n-1 WHERE " REC_BUCKET_KEY("old") ";" \
  "DELETE FROM rec_list_totals WHERE " REC_BUCKET_KEY("old") " AND n=0;"

static int rec_list_publish(RFStore *db)
{
  /* Compare against the old committed keys, not intermediate results from
   * clearing stage 0 and promoting stage 1 (or from retiring overlays). */
  return sql(db,"DELETE FROM rec_list_keys WHERE NOT EXISTS"
    "(SELECT 1 FROM rec_items WHERE stage=0 AND id=rec_list_keys.id);"
    REC_LIST_MERGE("1")
    "UPDATE rec_list_pending_version SET version=version+1;"
    "DELETE FROM rec_list_batch WHERE kind='snapshot';");
}

/* Keep one ordered head per source. A cold All Episodes open can then
 * find its first active key without faulting in every source index leaf.
 * Legacy NULL dates sort first. A move can change both source heads. */
#define REC_HEAD_ADD \
  "INSERT INTO rec_list_heads VALUES(new.source,new.date_key,new.id) ON CONFLICT(source) DO UPDATE SET " \
  "date_key=excluded.date_key,id=excluded.id WHERE excluded.date_key<date_key OR " \
  "(excluded.date_key IS NULL AND date_key IS NOT NULL) OR (excluded.date_key IS date_key AND excluded.id<id);"
#define REC_HEAD_REMOVE \
  "DELETE FROM rec_list_heads WHERE source=old.source AND id=old.id;" \
  "INSERT INTO rec_list_heads SELECT source,date_key,id FROM rec_list_keys INDEXED BY rec_list_source_date " \
  "WHERE source=old.source ORDER BY date_key,id LIMIT (changes()>0);"
static int rec_list_heads(RFStore *db)
{
  return sql(db,
    "CREATE TABLE IF NOT EXISTS rec_list_heads(source TEXT PRIMARY KEY,date_key INTEGER,id TEXT NOT NULL) WITHOUT ROWID;"
    "CREATE TRIGGER IF NOT EXISTS rec_head_add AFTER INSERT ON rec_list_keys BEGIN " REC_HEAD_ADD "END;"
    "CREATE TRIGGER IF NOT EXISTS rec_head_remove AFTER DELETE ON rec_list_keys BEGIN " REC_HEAD_REMOVE "END;"
    "CREATE TRIGGER IF NOT EXISTS rec_head_move AFTER UPDATE OF source,stamp,id ON rec_list_keys "
    "WHEN (old.source,old.stamp,old.id) IS NOT (new.source,new.stamp,new.id) BEGIN "
    REC_HEAD_REMOVE REC_HEAD_ADD "END;"
    "INSERT OR IGNORE INTO rec_list_schema VALUES(5);") &&
    (!sqlite3_changes(db->db) || sql(db,"DELETE FROM rec_list_heads;"
      "INSERT INTO rec_list_heads SELECT k.source,k.date_key,k.id FROM (SELECT DISTINCT source FROM rec_list_totals) s "
      "CROSS JOIN rec_list_keys k ON k.id=(SELECT id FROM rec_list_keys INDEXED BY rec_list_source_date "
      "WHERE source=s.source ORDER BY date_key,id LIMIT 1);"));
}
#undef REC_HEAD_ADD
#undef REC_HEAD_REMOVE

static int rec_list_schema(RFStore *db)
{
  /* REPLACE does not fire DELETE triggers by default. Always recalculate the
   * new key on INSERT; updating only an outbox receipt or queue ordinal has
   * no effect. Stage 1 never contributes to the visible index. */
  int ok=sql(db,
    "CREATE TABLE IF NOT EXISTS rec_list_keys(id TEXT PRIMARY KEY,source TEXT NOT NULL,stamp INTEGER,"
    "seen INTEGER NOT NULL,progress INTEGER NOT NULL,history INTEGER NOT NULL,"
    /* Same-direction composite keys allow a true seek across date ties. */
    "date_key INTEGER AS (-stamp) VIRTUAL,history_key INTEGER AS (-history) VIRTUAL) WITHOUT ROWID;"
    "CREATE TABLE IF NOT EXISTS rec_list_totals(source TEXT,seen INTEGER,progress INTEGER,listened INTEGER,"
    "n INTEGER NOT NULL,PRIMARY KEY(source,seen,progress,listened)) WITHOUT ROWID;"
    "CREATE INDEX IF NOT EXISTS rec_pending_latest ON rec_pending(id);"
    "CREATE VIEW IF NOT EXISTS rec_list_input AS SELECT i.id,i.source,i.stamp,"
    REC_PENDING_SEEN("i.id","i.read") " AS seen,"
    "coalesce(" REC_POD_RESUMABLE ",0) AS progress,max(coalesce(p.listened,0),coalesce(p.completed,0)) AS history "
    "FROM rec_items i LEFT JOIN rec_podcasts p ON p.stage=0 AND p.id=i.id WHERE i.stage=0;"
    "CREATE TRIGGER IF NOT EXISTS rec_list_add AFTER INSERT ON rec_list_keys BEGIN " REC_BUCKET_ADD "END;"
    "CREATE TRIGGER IF NOT EXISTS rec_list_remove AFTER DELETE ON rec_list_keys BEGIN " REC_BUCKET_REMOVE "END;"
    "CREATE TRIGGER IF NOT EXISTS rec_list_change AFTER UPDATE ON rec_list_keys "
    "WHEN NOT EXISTS(SELECT 1 FROM rec_list_batch WHERE kind='seen') "
    "AND (old.source,old.seen,old.progress,old.history>0) IS NOT (new.source,new.seen,new.progress,new.history>0) "
    "BEGIN " REC_BUCKET_REMOVE REC_BUCKET_ADD "END;"
    /* Empty in every committed generation. Only the REC projection triggers
     * consult this flag, so unrelated triggers still observe application writes. */
    "CREATE TABLE IF NOT EXISTS rec_list_batch(kind TEXT PRIMARY KEY) WITHOUT ROWID;"
    "CREATE TABLE IF NOT EXISTS rec_list_pending_version(version INTEGER NOT NULL);"
    "INSERT INTO rec_list_pending_version SELECT 0 WHERE NOT EXISTS(SELECT 1 FROM rec_list_pending_version);"
    "CREATE TABLE IF NOT EXISTS rec_list_schema(singleton INTEGER PRIMARY KEY);"
    /* Keep the previous markers. Markers 3 and 4 only replace trigger bodies;
     * marker 1 below still governs the one-time backfill. */
    "INSERT OR IGNORE INTO rec_list_schema VALUES(2);INSERT OR IGNORE INTO rec_list_schema VALUES(3),(4);") &&
    (!sqlite3_changes(db->db) || rec_replace_list_triggers(db)) &&
    sql(db,REC_LIST_CHANGED("rec_items","stage,id,source,stamp,read")) &&
    sql(db,REC_LIST_CHANGED("rec_podcasts","stage,id,duration,position,listened,completed")) && sql(db,
    "CREATE TRIGGER IF NOT EXISTS rec_pending_list_insert AFTER INSERT ON rec_pending WHEN " REC_LIST_AUTO " BEGIN "
      REC_PENDING_REFRESH("new.id","") "END;"
    "CREATE TRIGGER IF NOT EXISTS rec_pending_list_delete AFTER DELETE ON rec_pending WHEN " REC_LIST_AUTO " BEGIN "
      REC_PENDING_REFRESH("old.id","") "END;") && sql(db,
    "CREATE TRIGGER IF NOT EXISTS rec_pending_list_update AFTER UPDATE OF id,desired ON rec_pending WHEN " REC_LIST_AUTO " BEGIN "
      REC_PENDING_REFRESH("old.id"," AND old.id IS NOT new.id") REC_PENDING_REFRESH("new.id","") "END;"
    /* A one-time backfill in the schema transaction (even for empty stores).
     * Never rebuild a projection as part of opening a REC pane. */
    "INSERT OR IGNORE INTO rec_list_schema VALUES(" REC_LIST_BACKFILLED ");");
  /* Build new secondary trees from sorted keys, not by splitting pages
   * during backfill. Keep the same indexes and sort order; their creation,
   * the buckets and the readiness marker commit (or roll back) together. */
  return ok && (!sqlite3_changes(db->db) || sql(db,"INSERT INTO rec_list_keys SELECT * FROM rec_list_input;")) &&
    sql(db,
      "CREATE INDEX IF NOT EXISTS rec_list_date ON rec_list_keys(date_key,id);"
      "CREATE INDEX IF NOT EXISTS rec_list_seen ON rec_list_keys(seen,date_key,id);"
      "CREATE INDEX IF NOT EXISTS rec_list_up_next ON rec_list_keys(stamp,id) WHERE seen=0;"
      "CREATE INDEX IF NOT EXISTS rec_list_source_date ON rec_list_keys(source,date_key,id);"
      "CREATE INDEX IF NOT EXISTS rec_list_progress ON rec_list_keys(date_key,id) WHERE progress=1;"
      "CREATE INDEX IF NOT EXISTS rec_list_history ON rec_list_keys(history_key,date_key,id);") && rec_list_heads(db);
}
int rf_rec_list_indexed(RFStore *db)
{
  sqlite3_stmt *q=NULL;
  int found=sqlite3_prepare_v2(db->db,"SELECT 1 FROM rec_list_schema WHERE singleton=" REC_LIST_BACKFILLED,
                               -1,&q,NULL)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW;
  sqlite3_finalize(q);
  return found;
}
#undef REC_LIST_BACKFILLED
#undef REC_BUCKET_ADD
#undef REC_BUCKET_REMOVE
#undef REC_BUCKET_KEY
#undef REC_PENDING_REFRESH
#undef REC_LIST_CHANGED
#undef REC_LIST_REFRESH
#undef REC_LIST_AUTO
#undef REC_LIST_MERGE
