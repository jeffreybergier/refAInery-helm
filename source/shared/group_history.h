#ifndef RF_GROUP_HISTORY_H
#define RF_GROUP_HISTORY_H
/* Private store implementation. Merge only already-synced agent output, never
 * delegated prompts or a child's outbox. Keep the owning thread in each ID so
 * opening a preview and restoring a reading anchor cannot cross sessions. */
#define GROUP_MEMBERS \
  "WITH members(k) AS (SELECT ?1 UNION ALL SELECT c.key FROM sessions r JOIN sessions c " \
  "ON c.is_root=0 AND c.key!=r.key AND c.m_request=r.m_request AND c.m_run=r.m_run " \
  "WHERE r.key=?1 AND r.is_root=1 AND (r.m_request!='' OR r.m_run!='') " \
  "AND NOT EXISTS(SELECT 1 FROM floor_view v WHERE v.id=c.key AND v.tip!=0))"
#define GROUP_CARDS GROUP_MEMBERS \
  ", cards AS (SELECT e.rowid AS rid,e.thread,e.time,e.occurred_ms AS stamp,e.id," \
  "CASE WHEN e.thread=?1 THEN e.id ELSE e.thread||'/'||e.id END AS uid " \
  "FROM members JOIN entries e ON e.thread=members.k AND e.module=2 " \
  "WHERE e.thread=?1 OR (e.occurred_ms>0 AND (e.card IN ('answer','report','error','call','result','spawn') " \
  "OR (?2=4 AND e.card='thinking')))) "
#define GROUP_ASC "stamp,thread,time,id"
#define GROUP_DESC "stamp DESC,thread DESC,time DESC,id"

int rf_group_contains(RFStore *store, const char *thread, const char *child)
{
  sqlite3_stmt *q = NULL;
  int found = sqlite3_prepare_v2(store->db,GROUP_MEMBERS " SELECT 1 FROM members WHERE k=?2",-1,&q,NULL)==SQLITE_OK &&
    BIND_TEXT(q,1,thread)==SQLITE_OK && BIND_TEXT(q,2,child)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW;
  sqlite3_finalize(q);
  return found;
}

static int group_prepare(RFStore *store, const char *query, const char *thread, int tier, sqlite3_stmt **q)
{
  if (tier!=3 && tier!=4) return SQLITE_RANGE;
  int rc = sqlite3_prepare_v2(store->db,query,-1,q,NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(*q,1,thread);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(*q,2,tier);
  return rc;
}

int rf_group_count(RFStore *store, const char *thread, int tier, long *out)
{
  sqlite3_stmt *q = NULL;
  int rc = group_prepare(store,GROUP_CARDS "SELECT count(*) FROM cards",thread,tier,&q);
  if (rc == SQLITE_OK) rc = sqlite3_step(q);
  if (rc == SQLITE_ROW) { *out = (long)sqlite3_column_int64(q,0); rc = SQLITE_OK; }
  return finish(q,rc);
}

long rf_group_position(RFStore *store, const char *thread, int tier, const char *id, int newest)
{
  const char *sql = newest ? GROUP_CARDS "SELECT n FROM (SELECT uid,row_number() OVER(ORDER BY " GROUP_DESC ")-1 n FROM cards) WHERE uid=?3" :
    GROUP_CARDS "SELECT n FROM (SELECT uid,row_number() OVER(ORDER BY " GROUP_ASC ")-1 n FROM cards) WHERE uid=?3";
  sqlite3_stmt *q = NULL;
  long pos = -1;
  if (group_prepare(store,sql,thread,tier,&q)==SQLITE_OK && BIND_TEXT(q,3,id)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW)
    pos = (long)sqlite3_column_int64(q,0);
  sqlite3_finalize(q);
  return pos;
}

/* Sort keys before fetching bodies. Never sort the text of a long transcript. */
#define GROUP_PAGE GROUP_CARDS ", page AS (SELECT * FROM cards ORDER BY "
#define GROUP_BODY " LIMIT ?3 OFFSET ?4) SELECT p.time,p.uid,e.author," \
  "CASE WHEN m.redacted THEN '[Message redacted]' ELSE e.body END,e.card,e.context,e.occurred_ms,e.failed," \
  "p.thread,s.m_kind,s.m_agent,m.redacted FROM page p JOIN entries e ON e.rowid=p.rid" \
  ENTRY_META " LEFT JOIN sessions s ON s.key=p.thread ORDER BY "
int rf_group_window(RFStore *store, const char *thread, int tier, int newest,
                    long offset, RFEntry *rows, size_t limit, size_t *count)
{
  *count = 0;
  if (!limit || limit>RF_PAGE_MAX || offset<0) return SQLITE_RANGE;
  const char *sql = newest ? GROUP_PAGE "stamp,thread,time,id DESC" GROUP_BODY "p.stamp,p.thread,p.time,p.id DESC" :
    GROUP_PAGE "stamp DESC,thread DESC,time DESC,id DESC" GROUP_BODY "p.stamp DESC,p.thread DESC,p.time DESC,p.id DESC";
  sqlite3_stmt *q = NULL;
  int rc = group_prepare(store,sql,thread,tier,&q);
  if (rc==SQLITE_OK) rc = sqlite3_bind_int(q,3,(int)limit);
  if (rc==SQLITE_OK) rc = sqlite3_bind_int64(q,4,offset);
  while (rc==SQLITE_OK && (rc=sqlite3_step(q))==SQLITE_ROW) {
    RFEntry *e = rows + *count;
    memset(e,0,sizeof *e);
    rc = key(q,&e->key,e->id);
    if (rc==SQLITE_OK) rc = copy_column(q,2,e->author,sizeof e->author);
    e->redacted=sqlite3_column_int(q,11);
    if (rc==SQLITE_OK) rc=entry_preview(q,e);
    if (rc==SQLITE_OK) rc = copy_column(q,4,e->card,sizeof e->card);
    if (rc==SQLITE_OK) rc = copy_column(q,5,e->context,sizeof e->context);
    e->occurred_ms = sqlite3_column_int64(q,6);
    e->failed = sqlite3_column_int(q,7);
    const char *owner=(const char *)sqlite3_column_text(q,8);
    if (!owner) { rc=SQLITE_NOMEM; break; }
    if (rc==SQLITE_OK && strcmp(owner,thread)) {
      char kind[RF_SMALL_SIZE], agent[RF_SMALL_SIZE];
      rc = copy_column(q,8,e->origin,sizeof e->origin);
      if (rc==SQLITE_OK) rc = copy_column(q,9,kind,sizeof kind);
      if (rc==SQLITE_OK) rc = copy_column(q,10,agent,sizeof agent);
      if (rc==SQLITE_OK) snprintf(e->speaker,sizeof e->speaker,"%s · %s",*kind ? kind : "Agent",agent);
    }
    if (rc==SQLITE_OK) ++*count;
  }
  rc=finish(q,rc);
  return rc==SQLITE_OK ? floor_preview_page(store,thread,rows,*count) : rc;
}
#endif
