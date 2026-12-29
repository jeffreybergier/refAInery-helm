/* Included by rec_sync.h. Small, rebuildable read index on the published
 * REC generation. Per-source buckets make exact counts independent of the
 * episode archive and the size of pending bulk read/played operations. */
#include "rec_podcast_policy.h"

#define REC_LIST_REFRESH(id) "DELETE FROM rec_list_keys WHERE id=" id ";" \
  "INSERT INTO rec_list_keys SELECT * FROM rec_list_input WHERE id=" id ";"
#define REC_LIST_CHANGED(table, columns) \
  "CREATE TRIGGER IF NOT EXISTS " table "_list_insert AFTER INSERT ON " table \
    " WHEN new.stage=0 BEGIN " REC_LIST_REFRESH("new.id") "END;" \
  "CREATE TRIGGER IF NOT EXISTS " table "_list_delete AFTER DELETE ON " table \
    " WHEN old.stage=0 BEGIN " REC_LIST_REFRESH("old.id") "END;" \
  "CREATE TRIGGER IF NOT EXISTS " table "_list_update AFTER UPDATE OF " columns " ON " table \
    " WHEN old.stage=0 OR new.stage=0 BEGIN " \
    "DELETE FROM rec_list_keys WHERE old.stage=0 AND old.id<>new.id AND id=old.id;" \
    REC_LIST_REFRESH("new.id") "END;"
#define REC_BUCKET_KEY(row) "source=" row ".source AND seen=" row ".seen AND progress=" row ".progress" \
  " AND listened=(" row ".history>0)"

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
    "CREATE INDEX IF NOT EXISTS rec_list_date ON rec_list_keys(date_key,id);"
    "CREATE INDEX IF NOT EXISTS rec_list_seen ON rec_list_keys(seen,date_key,id);"
    "CREATE INDEX IF NOT EXISTS rec_list_up_next ON rec_list_keys(stamp,id) WHERE seen=0;"
    "CREATE INDEX IF NOT EXISTS rec_list_source_date ON rec_list_keys(source,date_key,id);"
    "CREATE INDEX IF NOT EXISTS rec_list_progress ON rec_list_keys(date_key,id) WHERE progress=1;"
    "CREATE INDEX IF NOT EXISTS rec_list_history ON rec_list_keys(history_key,date_key,id);"
    "CREATE INDEX IF NOT EXISTS rec_pending_latest ON rec_pending(id);"
    "CREATE VIEW IF NOT EXISTS rec_list_input AS SELECT i.id,i.source,i.stamp,"
    "coalesce((SELECT desired FROM rec_pending WHERE id=i.id ORDER BY rowid DESC LIMIT 1),i.read,0) AS seen,"
    "coalesce(" REC_POD_RESUMABLE ",0) AS progress,max(coalesce(p.listened,0),coalesce(p.completed,0)) AS history "
    "FROM rec_items i LEFT JOIN rec_podcasts p ON p.stage=0 AND p.id=i.id WHERE i.stage=0;"
    "CREATE TRIGGER IF NOT EXISTS rec_list_add AFTER INSERT ON rec_list_keys BEGIN "
      "INSERT INTO rec_list_totals VALUES(new.source,new.seen,new.progress,new.history>0,1) "
      "ON CONFLICT(source,seen,progress,listened) DO UPDATE SET n=n+1; END;"
    "CREATE TRIGGER IF NOT EXISTS rec_list_remove AFTER DELETE ON rec_list_keys BEGIN "
      "UPDATE rec_list_totals SET n=n-1 WHERE " REC_BUCKET_KEY("old") ";"
      "DELETE FROM rec_list_totals WHERE " REC_BUCKET_KEY("old") " AND n=0; END;") && sql(db,
    REC_LIST_CHANGED("rec_items","stage,id,source,stamp,read")
    REC_LIST_CHANGED("rec_podcasts","stage,id,duration,position,listened,completed")
    "CREATE TRIGGER IF NOT EXISTS rec_pending_list_insert AFTER INSERT ON rec_pending BEGIN "
      REC_LIST_REFRESH("new.id") "END;"
    "CREATE TRIGGER IF NOT EXISTS rec_pending_list_delete AFTER DELETE ON rec_pending BEGIN "
      REC_LIST_REFRESH("old.id") "END;"
    "CREATE TRIGGER IF NOT EXISTS rec_pending_list_update AFTER UPDATE OF id,desired ON rec_pending BEGIN "
      "DELETE FROM rec_list_keys WHERE id=old.id AND old.id<>new.id;"
      "INSERT INTO rec_list_keys SELECT * FROM rec_list_input WHERE id=old.id AND old.id<>new.id;"
      REC_LIST_REFRESH("new.id") "END;"
    /* A one-time backfill in the schema transaction (even for empty stores).
     * Never rebuild a projection as part of opening a REC pane. */
    "CREATE TABLE IF NOT EXISTS rec_list_schema(singleton INTEGER PRIMARY KEY);"
    "INSERT OR IGNORE INTO rec_list_schema VALUES(1);");
  return ok && (!sqlite3_changes(db->db) || sql(db,"INSERT INTO rec_list_keys SELECT * FROM rec_list_input;"));
}
#undef REC_BUCKET_KEY
#undef REC_LIST_CHANGED
#undef REC_LIST_REFRESH
