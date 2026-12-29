/* Included by rec_sync.h before the list schema. A snapshot publication
 * changes the local generation even at the same cursor. Overlay clocks follow the
 * effective seen projection rather than the outbox or SQLite's WAL commits. */
#include "rec_snapshot.h"

_Static_assert(RF_REC==3,"REC cursor triggers use the persisted module number");
#define REC_PUBLISHED "UPDATE rec_snapshot_versions SET version=version+1 WHERE kind='published';"

/* `sources` produces source IDs that actually changed, prior to netting bucket
 * counts. Use the same filter for a single pending edit and a whole batch. */
#define REC_SEEN_CLOCKS(guard,sources) \
  "UPDATE rec_snapshot_versions SET version=version+1 WHERE " guard \
  "kind IN ('news','podcast','podcast_active') AND EXISTS(" \
  "SELECT 1 FROM (" sources ") d WHERE CASE rec_snapshot_versions.kind WHEN 'news' THEN " \
    "EXISTS(SELECT 1 FROM rec_sources s WHERE s.stage=0 AND s.id=d.source AND (s.active=1 OR " \
      "EXISTS(SELECT 1 FROM rec_news_known k WHERE k.stage=0 AND k.id=d.source))) OR " \
    "EXISTS(SELECT 1 FROM rec_folders f WHERE f.stage=0 AND f.source=d.source) ELSE " \
    "EXISTS(SELECT 1 FROM rec_shows h JOIN rec_sources s ON s.stage=0 AND s.id=h.id " \
      "WHERE h.stage=0 AND h.id=d.source AND h.known=1 AND " \
      "(rec_snapshot_versions.kind='podcast' OR h.active=1)) END);"

static int rec_snapshot_schema(RFStore *db)
{
  return sql(db,REC_SNAPSHOT_SCHEMA
    "INSERT OR IGNORE INTO rec_snapshot_versions VALUES('published',0),('news',0),('podcast',0),('podcast_active',0);"
    "CREATE TRIGGER IF NOT EXISTS rec_snapshot_publish_insert AFTER INSERT ON cursors WHEN new.module=3 BEGIN "
      REC_PUBLISHED "END;"
    "CREATE TRIGGER IF NOT EXISTS rec_snapshot_publish_update AFTER UPDATE ON cursors WHEN old.module=3 OR new.module=3 BEGIN "
      REC_PUBLISHED "END;"
    "CREATE TRIGGER IF NOT EXISTS rec_snapshot_publish_delete AFTER DELETE ON cursors WHEN old.module=3 BEGIN "
      REC_PUBLISHED "END;");
}
#undef REC_PUBLISHED
