/* Included by podcast_cache_rows.inc. Track the visible device projection,
 * not bytes transferred, validation timestamps, pins or requests. */
#include "rec_snapshot.h"

/* A ready row's verification also controls Checking vs. offline Play in
 * episode notes. It never changes Downloaded membership. */
#define POD_FILE_LABEL(row) "CASE " row ".state WHEN 'ready' THEN 'ready:'||" row ".verified WHEN 'pending' THEN 'pending' " \
  "WHEN 'failed' THEN 'failed:'||" row ".error WHEN 'stream' THEN 'stream' WHEN 'temporary' THEN 'stream' END"
#define POD_FILE_VALUE(row) "CASE WHEN rec_snapshot_versions.kind='downloaded' THEN " \
  "CASE WHEN " row ".state='ready' THEN 'ready' END ELSE " POD_FILE_LABEL(row) " END"
#define POD_MATCHED_FILE(row) "(CASE WHEN p.id=" row ".id AND p.ref=" row ".ref THEN " POD_FILE_VALUE(row) " END)"
#define POD_VISIBLE_FILES "SELECT 1 FROM rec_podcasts p " \
  "JOIN rec_items i ON i.stage=0 AND i.id=p.id JOIN rec_shows h ON h.stage=0 AND h.id=i.source AND h.known=1 " \
  "JOIN rec_sources s ON s.stage=0 AND s.id=i.source WHERE p.stage=0 AND p.ref<>'' AND "

/* Inspect the old row before a REPLACE: it may not fire DELETE. Match each
 * side against the current catalog, excluding stale refs and unknown shows.
 * A publication changing the catalog side also changes its generation. */
static int pod_snapshot_schema(RFStore *db)
{
  return sqlite3_exec(db->db,REC_SNAPSHOT_SCHEMA
    "DROP TRIGGER IF EXISTS podcast_ready_insert;DROP TRIGGER IF EXISTS podcast_ready_delete;"
    "DROP TRIGGER IF EXISTS podcast_ready_update;DROP TABLE IF EXISTS podcast_ready_version;"
    /* Zero is reserved for a lane that has not installed its clocks. */
    "INSERT OR IGNORE INTO rec_snapshot_versions VALUES('files',1),('downloaded',1),('settings',1);"
    "CREATE TRIGGER IF NOT EXISTS podcast_snapshot_insert BEFORE INSERT ON podcast_files "
    "WHEN NOT EXISTS(SELECT 1 FROM podcast_files f WHERE f.id=new.id AND "
      "(f.ref," POD_FILE_LABEL("f") ") IS (new.ref," POD_FILE_LABEL("new") ")) BEGIN "
      "UPDATE rec_snapshot_versions SET version=version+1 WHERE (kind IN ('files','downloaded') AND EXISTS("
        POD_VISIBLE_FILES "p.id=new.id AND " POD_MATCHED_FILE("new") " IS NOT "
        "(SELECT " POD_MATCHED_FILE("f") " FROM podcast_files f WHERE f.id=new.id))) OR (kind='settings' AND "
          "(new.state='failed') IS NOT EXISTS(SELECT 1 FROM podcast_files WHERE id=new.id AND state='failed')); END;",
    NULL,NULL,NULL)==SQLITE_OK && sqlite3_exec(db->db,
    "CREATE TRIGGER IF NOT EXISTS podcast_snapshot_delete AFTER DELETE ON podcast_files BEGIN "
      "UPDATE rec_snapshot_versions SET version=version+1 WHERE (kind IN ('files','downloaded') AND EXISTS("
        POD_VISIBLE_FILES "p.id=old.id AND " POD_MATCHED_FILE("old") " IS NOT NULL)) "
        "OR (kind='settings' AND old.state='failed'); END;"
    "CREATE TRIGGER IF NOT EXISTS podcast_snapshot_update AFTER UPDATE OF id,ref,state,error,verified ON podcast_files "
      "WHEN (old.id,old.ref," POD_FILE_LABEL("old") ") IS NOT (new.id,new.ref," POD_FILE_LABEL("new") ") BEGIN "
      "UPDATE rec_snapshot_versions SET version=version+1 WHERE (kind IN ('files','downloaded') AND EXISTS("
        POD_VISIBLE_FILES "p.id IN (old.id,new.id) AND "
        POD_MATCHED_FILE("old") " IS NOT " POD_MATCHED_FILE("new") ")) "
        "OR (kind='settings' AND (old.state='failed') IS NOT (new.state='failed')); END;"
    "CREATE TRIGGER IF NOT EXISTS podcast_snapshot_settings AFTER UPDATE ON podcast_settings "
      "WHEN (old.allow_other,old.wifi,old.usage,old.available,old.persisted,old.error) IS NOT "
           "(new.allow_other,new.wifi,new.usage,new.available,new.persisted,new.error) BEGIN "
      "UPDATE rec_snapshot_versions SET version=version+1 WHERE kind='settings'; END;",
    NULL,NULL,NULL)==SQLITE_OK;
}
#undef POD_VISIBLE_FILES
#undef POD_MATCHED_FILE
#undef POD_FILE_VALUE
#undef POD_FILE_LABEL
