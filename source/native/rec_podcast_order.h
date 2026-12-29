/* Included by rec_sync.h. The SQL callers already hold the write transaction.
 * Keep the canonical order sparse and independent of the visible projection,
 * so rejecting an edit or replacing a snapshot never needs an inverse edit. */
// @relation(RF-SW-REC-POD-004, scope=range_start, role=Implementation)
static int podcast_order_one(RFStore *db,const char *id,const char *action,const char *before)
{
  sqlite3_stmt *s=NULL;
  int rc=sqlite3_prepare_v2(db->db,"SELECT ordinal,"
    "coalesce((SELECT ordinal FROM rec_podcasts WHERE stage=0 AND id=?2),0),"
    "coalesce((SELECT max(ordinal) FROM rec_podcasts WHERE stage=0 AND ordinal>0),0) "
    "FROM rec_podcasts WHERE stage=0 AND id=?1",-1,&s,NULL);
  if (rc==SQLITE_OK) rc=sqlite3_bind_text(s,1,id,-1,SQLITE_STATIC);
  if (rc==SQLITE_OK) rc=sqlite3_bind_text(s,2,before,-1,SQLITE_STATIC);
  if (rc==SQLITE_OK) rc=sqlite3_step(s);
  if (rc!=SQLITE_ROW) { sqlite3_finalize(s); return rc==SQLITE_DONE; }
  long long old=sqlite3_column_int64(s,0), anchor=sqlite3_column_int64(s,1), last=sqlite3_column_int64(s,2);
  sqlite3_finalize(s);

  if (!strcmp(action,"enqueue")) {
    return old || mail_sql(db,"UPDATE rec_podcasts SET ordinal=%lld WHERE stage=0 AND id=%Q",last+1,id);
  }
  if (!old) return 1;
  if (!strcmp(action,"move")) {
    /* If the anchor vanished, wait for the definitive server outcome rather
     * than silently turning the attempted move into an append. */
    if (*before && (!anchor || !strcmp(before,id))) return 1;
    long long dest=*before ? anchor-(old<anchor) : last;
    if (dest==old) return 1;
    return mail_sql(db,"UPDATE rec_podcasts SET ordinal=CASE WHEN id=%Q THEN %lld ELSE ordinal+%d END "
      "WHERE stage=0 AND ordinal BETWEEN %lld AND %lld",id,dest,old<dest ? -1 : 1,
      old<dest ? old : dest,old<dest ? dest : old);
  }
  /* remove and complete both remove the episode, not its history. */
  return (!strcmp(action,"remove") || !strcmp(action,"complete")) &&
    mail_sql(db,"UPDATE rec_podcasts SET ordinal=CASE WHEN id=%Q THEN 0 ELSE ordinal-1 END "
    "WHERE stage=0 AND ordinal>0 AND ordinal>=%lld",id,old);
}

int rf_rec_podcast_order(RFStore *db)
{
  /* Only visit current and canonical queue members, not the episode archive. */
  if (!sql(db,"UPDATE rec_podcasts SET ordinal=coalesce((SELECT o.ordinal FROM rec_pod_order o "
      "WHERE o.stage=0 AND o.id=rec_podcasts.id),0) WHERE stage=0 AND ordinal>0 AND ordinal IS NOT "
      "(SELECT o.ordinal FROM rec_pod_order o WHERE o.stage=0 AND o.id=rec_podcasts.id);"
      "UPDATE rec_podcasts SET ordinal=(SELECT o.ordinal FROM rec_pod_order o WHERE o.stage=0 AND o.id=rec_podcasts.id) "
      "WHERE stage=0 AND ordinal=0 AND id IN (SELECT id FROM rec_pod_order WHERE stage=0)")) return 0;
  sqlite3_stmt *s=NULL;
  int rc=sqlite3_prepare_v2(db->db,"SELECT id,action,before_id FROM rec_pod_pending p JOIN outbox o "
    "ON o.operation=p.op ORDER BY o.rowid",-1,&s,NULL);
  int ok=rc==SQLITE_OK;
  while (ok && (rc=sqlite3_step(s))==SQLITE_ROW)
    ok=podcast_order_one(db,(const char *)sqlite3_column_text(s,0),
      (const char *)sqlite3_column_text(s,1),(const char *)sqlite3_column_text(s,2));
  sqlite3_finalize(s);
  return ok && rc==SQLITE_DONE;
}

static int rec_publish_epoch(RFStore *db,const char *cursor)
{
  /* Remember the epoch being replaced. A late receipt from that epoch must
   * not mask the replacement; an ACK from an unseen epoch waits for sync. */
  return mail_sql(db,"DELETE FROM rec_retired_epochs WHERE epoch=substr(%Q,1,36);"
    "INSERT OR IGNORE INTO rec_retired_epochs SELECT substr(cursor,1,36) FROM cursors "
    "WHERE module=3 AND length(cursor)>=38 AND substr(cursor,1,36)!=substr(%Q,1,36)",cursor,cursor);
}

int rf_rec_retire(RFStore *db)
{
  /* Receipt recovery changes overlays, never the canonical rows. */
  const char *covered="until IS NOT NULL AND (substr(until,1,36) IN rec_retired_epochs OR EXISTS("
    "SELECT 1 FROM cursors WHERE module=3 AND substr(cursor,1,36)=substr(until,1,36) "
    "AND CAST(substr(cursor,38) AS INTEGER)>=CAST(substr(until,38) AS INTEGER)))";
  return mail_sql(db,"DELETE FROM rec_pending WHERE %s;DELETE FROM rec_pod_pending WHERE %s",covered,covered);
}
// @relation(RF-SW-REC-POD-004, scope=range_end)
