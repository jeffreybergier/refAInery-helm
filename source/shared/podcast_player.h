#ifndef RF_PODCAST_PLAYER_H
#define RF_PODCAST_PLAYER_H
#include "media_session.h"
#include "podcast.h"
#include <string.h>

// @relation(RF-SW-HELM-POD-003, RF-SW-REC-POD-004, scope=range_start, role=Implementation)
static inline RFMediaResult rf_podcast_player_lookup(RFStore *db, const char *query,
    const char *id, RFMediaEntry *out)
{
  if (!db->db) return RF_MEDIA_MISSING;
  sqlite3_stmt *s = NULL;
  RFMediaResult result = RF_MEDIA_IO;
  if (sqlite3_prepare_v2(db->db, query, -1, &s, NULL) == SQLITE_OK &&
      sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT) == SQLITE_OK) {
    int rc = sqlite3_step(s);
    if (rc == SQLITE_ROW) {
      *out = (RFMediaEntry){0};
      strcpy(out->label.item.scope, "podcast");
      sqlite3_snprintf(sizeof out->label.item.id, out->label.item.id, "%s", sqlite3_column_text(s, 0));
      sqlite3_snprintf(sizeof out->label.title, out->label.title, "%s", sqlite3_column_text(s, 1));
      sqlite3_snprintf(sizeof out->label.channel, out->label.channel, "%s", sqlite3_column_text(s, 2));
      out->duration_ms = sqlite3_column_int64(s, 3);
      out->bookmark_ms = sqlite3_column_int64(s, 4);
      result = RF_MEDIA_OK;
    } else if (rc == SQLITE_DONE) result = RF_MEDIA_EMPTY;
  }
  sqlite3_finalize(s);
  return result;
}

#define RF_PODCAST_PLAYER_FIELDS "SELECT p.id,i.title,h.title,p.duration,p.position FROM rec_podcasts p " \
  "LEFT JOIN rec_items i ON i.stage=0 AND i.id=p.id LEFT JOIN rec_shows h ON h.stage=0 AND h.id=i.source " \
  "WHERE p.stage=0 AND "

static inline RFMediaResult rf_podcast_player_entry(RFStore *db, const char *id, RFMediaEntry *out)
{
  return rf_podcast_player_lookup(db, RF_PODCAST_PLAYER_FIELDS "p.id=?1", id, out);
}

static inline RFMediaResult rf_podcast_player_next(RFStore *db, const char *id, RFMediaEntry *out)
{
  /* This is the published/optimistic queue, not a cached playlist. A selection
   * outside Up Next starts at its head after finishing. Keep unavailable rows
   * in order so they can be shown and retried instead of silently skipped. */
  return rf_podcast_player_lookup(db, RF_PODCAST_PLAYER_FIELDS
      "p.ordinal>0 AND p.ordinal>coalesce((SELECT ordinal FROM rec_podcasts WHERE stage=0 AND id=?1),0) "
      "ORDER BY p.ordinal,p.id LIMIT 1", id, out);
}
#undef RF_PODCAST_PLAYER_FIELDS

static inline RFMediaResult rf_podcast_player_intent(RFStore *db, int writable, const RFMediaObservation *o)
{
  if (!writable) return RF_MEDIA_OK; /* Read-only playback can still advance. */
  int complete = o->kind == RF_MEDIA_OBS_COMPLETE;
  if (!complete && o->position_ms < 0) return RF_MEDIA_OK;
  return rf_podcast_queue(db, o->item.id, complete ? "complete" : "checkpoint", complete ? 0 : o->position_ms, 0, NULL)
    ? RF_MEDIA_OK : RF_MEDIA_BUSY;
}
// @relation(RF-SW-HELM-POD-003, RF-SW-REC-POD-004, scope=range_end)
#endif
