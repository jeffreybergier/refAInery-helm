#ifndef RF_REC_SNAPSHOT_H
#define RF_REC_SNAPSHOT_H
#include "store.h"
#include <string.h>

/* These clocks are written with the projections, not with sync notifications.
 * Absent media clocks are zero until the media lane initializes its schema. */
#define REC_SNAPSHOT_SCHEMA "CREATE TABLE IF NOT EXISTS rec_snapshot_versions(" \
  "kind TEXT PRIMARY KEY,version INTEGER NOT NULL) WITHOUT ROWID;"

typedef struct {
  char cursor[RF_CURSOR_SIZE];
  sqlite3_int64 published,news,podcast,podcast_active,files,downloaded,settings;
  int pending,podcast_pending;
  int valid;
} RFRecSnapshot;

#ifdef RF_NOC_CLIENT
/* One statement on the UI at handoff; on the worker/initial fill, run inside
 * the same read transaction as the rows. The wire cursor is also the token
 * for bulk operations; the local publication clock covers same-cursor resets. */
static inline int rec_snapshot_read(RFStore *db,RFRecSnapshot *out)
{
  *out=(RFRecSnapshot){0};
  sqlite3_stmt *s=NULL;
  int ok=sqlite3_prepare_v2(db->db,"SELECT coalesce((SELECT cursor FROM cursors WHERE module=?1),''),"
    "(SELECT version FROM rec_snapshot_versions WHERE kind='published'),"
    "(SELECT version FROM rec_snapshot_versions WHERE kind='news'),"
    "(SELECT version FROM rec_snapshot_versions WHERE kind='podcast'),"
    "(SELECT version FROM rec_snapshot_versions WHERE kind='podcast_active'),"
    "(SELECT version FROM rec_snapshot_versions WHERE kind='files'),"
    "(SELECT version FROM rec_snapshot_versions WHERE kind='downloaded'),"
    "(SELECT version FROM rec_snapshot_versions WHERE kind='settings'),"
    "EXISTS(SELECT 1 FROM rec_pending),EXISTS(SELECT 1 FROM rec_pod_pending)",-1,&s,NULL)==SQLITE_OK &&
    sqlite3_bind_int(s,1,RF_REC)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW;
  if (ok) {
    const unsigned char *cursor=sqlite3_column_text(s,0);
    int n=sqlite3_column_bytes(s,0);
    if (!cursor || n>=(int)sizeof out->cursor || memchr(cursor,0,(size_t)n) ||
        sqlite3_column_type(s,1)!=SQLITE_INTEGER || sqlite3_column_type(s,2)!=SQLITE_INTEGER ||
        sqlite3_column_type(s,3)!=SQLITE_INTEGER || sqlite3_column_type(s,4)!=SQLITE_INTEGER) ok=0;
    else {
      memcpy(out->cursor,cursor,(size_t)n+1);
      out->published=sqlite3_column_int64(s,1);
      out->news=sqlite3_column_int64(s,2);
      out->podcast=sqlite3_column_int64(s,3);
      out->podcast_active=sqlite3_column_int64(s,4);
      out->files=sqlite3_column_int64(s,5);
      out->downloaded=sqlite3_column_int64(s,6);
      out->settings=sqlite3_column_int64(s,7);
      out->pending=sqlite3_column_int(s,8);
      out->podcast_pending=sqlite3_column_int(s,9);
    }
  }
  sqlite3_finalize(s);
  return out->valid=ok;
}

static inline int rec_same_catalog(const RFRecSnapshot *a,const RFRecSnapshot *b)
{
  return a->valid && b->valid && a->published==b->published && !strcmp(a->cursor,b->cursor);
}

static inline int rec_snapshot_pending(const RFRecSnapshot *s,int podcast)
{
  return s->pending || (podcast && s->podcast_pending);
}

static inline int rec_active_unplayed(const char *scope)
{
  return !strcmp(scope,"up-next") || !strcmp(scope,"unplayed");
}

static inline int rec_same_page(const RFRecSnapshot *a,const RFRecSnapshot *b,int podcast,const char *scope)
{
  if (!rec_same_catalog(a,b)) return 0;
  if (!podcast) return a->news==b->news;
  /* Downloaded and the menu badge need membership, not transfer labels.
   * Other episode pages display transfer state but don't filter on it. */
  int same_marks=rec_active_unplayed(scope) ? a->podcast_active==b->podcast_active : a->podcast==b->podcast;
  return same_marks && (!*scope || !strcmp(scope,"downloaded") ?
    a->downloaded==b->downloaded : a->files==b->files);
}

static inline int rec_same_playlist(const RFRecSnapshot *a,const RFRecSnapshot *b,const char *scope)
{
  if (!rec_same_catalog(a,b)) return 0;
  if (!strcmp(scope,"downloaded")) return a->downloaded==b->downloaded;
  if (rec_active_unplayed(scope)) return a->podcast_active==b->podcast_active;
  if (!strcmp(scope,"played")) return a->podcast==b->podcast;
  return 1;
}
#endif
#endif
