#ifndef RF_GROUP_HISTORY_H
#define RF_GROUP_HISTORY_H
// @relation(RF-SW-HELM-021, RF-SW-HELM-023, scope=range_start, role=Implementation)
/* A branch must link every edge of the path. A legacy catalog with no
 * branch projection can only supply the unpinned same-run fallback. */
_Static_assert(FLOOR_DELEGATES==9,"branch projection section changed");
/* Seek each parent's children, including the legacy empty parent only at
 * the root. Keep the projected edge check even on indexed candidates. */
#define GROUP_BRANCH(fallback) \
  "WITH RECURSIVE members(k) AS (SELECT ?1 UNION SELECT c.key FROM members p JOIN sessions r ON r.key=?1 " \
  "CROSS JOIN sessions c INDEXED BY floor_children ON c.m_request=r.m_request AND c.m_run=r.m_run " \
  "AND coalesce(c.m_parent,'') IN (nullif(p.k,''),CASE WHEN p.k=r.key THEN '' END) " \
  "WHERE r.is_root=1 AND c.is_root=0 AND (r.m_request!='' OR r.m_run!='') " \
  "AND NOT EXISTS(SELECT 1 FROM floor_view v WHERE v.id=c.key AND v.tip!=0) " \
  "AND (" fallback "EXISTS(" \
  "SELECT 1 FROM floor_lines f INDEXED BY floor_delegates WHERE f.owner=p.k AND f.section=9 AND f.target=c.key)))"
#define GROUP_MEMBERS GROUP_BRANCH("NOT EXISTS(SELECT 1 FROM floor_view v WHERE v.id=p.k) OR ")

int rf_group_contains(RFStore *store,const char *thread,const char *child)
{
  sqlite3_stmt *q=NULL;
  int found=sqlite3_prepare_v2(store->db,GROUP_MEMBERS " SELECT 1 FROM members WHERE k=?2",-1,&q,NULL)==SQLITE_OK &&
    BIND_TEXT(q,1,thread)==SQLITE_OK && BIND_TEXT(q,2,child)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW;
  sqlite3_finalize(q);
  return found;
}

/* Filter changes replace the head and cursor together. Count old child
 * projections as pending, never as a part of the newly selected stream. */
#define PROJECTION_FILTERS \
  ", projections AS (SELECT m.k,t.tier,t.older," \
  "(coalesce(v.hide_errors,0)=coalesce(root.hide_errors,0) AND coalesce(v.usage,0)=coalesce(root.usage,0)) AS matches " \
  "FROM members m LEFT JOIN noc_transcripts t ON t.id=m.k LEFT JOIN floor_view v ON v.id=m.k " \
  "LEFT JOIN floor_view root ON root.id=?1) "
#define GROUP_PROJECTIONS GROUP_MEMBERS PROJECTION_FILTERS

/* Worker only. A legacy same-run display fallback is never permission to
 * fetch a session. Require every edge, and preserve positive retry times. */
int rf_group_schedule(RFStore *store,const char *root)
{
  sqlite3_stmt *q=NULL;
  /* Children own their presentation. A different filter is not a missing page. */
  int rc=sqlite3_prepare_v2(store->db,GROUP_BRANCH("")
    " UPDATE noc_history_jobs SET due=0 WHERE module=2 AND due<0 AND id IN ("
    "SELECT m.k FROM members m LEFT JOIN noc_transcripts t ON t.id=m.k WHERE m.k!=?1 "
    "AND NOT EXISTS(SELECT 1 FROM floor_view WHERE id=?1 AND tip!=0) "
    "AND (t.tier IS NULL OR t.older>0))",-1,&q,NULL);
  if (rc==SQLITE_OK) rc=BIND_TEXT(q,1,root);
  return write_and_finish(q,rc);
}

/* Read only index keys here. Bodies, relation metadata and documents are
 * resolved for the mounted window. Never write a staging B-tree on open. */
/* Recheck cached projections: a replica may still contain pre-upgrade Goal cards. */
#define GOAL_GATE " AND (?2>=2 OR (e.card!='spawn' AND NOT (e.card='report' AND e.agent_ref!=''))) "
#define STREAM_KEYS GROUP_PROJECTIONS \
  ", eligible AS (SELECT k,tier FROM projections WHERE k=?1 OR (matches AND (tier=?2 OR tier IS NULL))) " \
  "SELECT e.rowid,e.occurred_ms FROM eligible CROSS JOIN entries e INDEXED BY floor_event_time ON e.thread=eligible.k AND e.module=2 WHERE " \
  "(e.thread=?1 OR e.card IN ('goal','spawn','report') OR (e.actor='user' AND e.card IN ('prompt','steering')) " \
  "OR (eligible.tier=?2 AND e.card IN ('usage','error','result')) " \
  "OR (?2>=2 AND (e.card IN ('steering','answer','prompt') OR e.actor='harness')) OR (?2>=3 AND e.card!='thinking') OR ?2=4) " GOAL_GATE
#define SINGLE_KEYS "SELECT e.rowid,e.occurred_ms FROM entries e INDEXED BY floor_event_time WHERE e.module=2 AND e.thread=?1 " GOAL_GATE
#define TIME_ASC " ORDER BY (e.occurred_ms=0 AND e.time>=0),e.occurred_ms,e.thread,e.time,e.id"
#define TIME_DESC " ORDER BY (e.occurred_ms=0 AND e.time>=0) DESC,e.occurred_ms DESC,e.thread DESC,e.time DESC,e.id"

static int stream_members(RFStore *store,const char *thread,int tier,int all,int *pending,int *group)
{
  sqlite3_stmt *q=NULL;
  int rc=sqlite3_prepare_v2(store->db,GROUP_PROJECTIONS
    " SELECT sum(older>0 OR tier!=?2 OR tier IS NULL OR NOT matches),max(k!=?1 AND EXISTS("
    "SELECT 1 FROM entries INDEXED BY floor_event_time WHERE module=2 AND thread=k)) FROM projections WHERE k=?1 OR ?3",-1,&q,NULL);
  if (rc==SQLITE_OK) rc=BIND_TEXT(q,1,thread);
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(q,2,tier);
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(q,3,all);
  if (rc==SQLITE_OK && (rc=sqlite3_step(q))==SQLITE_ROW) {
    *pending=sqlite3_column_int(q,0);
    *group=sqlite3_column_int(q,1);
    rc=SQLITE_OK;
  }
  return finish(q,rc);
}

int rf_group_index(RFStore *store,const char *thread,int tier,int all,int newest,RFFloorTimeline *out)
{
  if (tier<1 || tier>4) return SQLITE_RANGE;
  RFFloorTimeline t={.newest=newest};
  int group=0;
  int rc=stream_members(store,thread,tier,all,&t.pending,&group);
  if (rc!=SQLITE_OK) return rc;
  const char *query=group ? (newest ? STREAM_KEYS TIME_DESC : STREAM_KEYS TIME_ASC) :
                            (newest ? SINGLE_KEYS TIME_DESC : SINGLE_KEYS TIME_ASC);
  sqlite3_stmt *q=NULL;
  rc=sqlite3_prepare_v2(store->db,query,-1,&q,NULL);
  if (rc==SQLITE_OK) rc=BIND_TEXT(q,1,thread);
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(q,2,tier);
  size_t capacity=0;
  while (rc==SQLITE_OK && (rc=sqlite3_step(q))==SQLITE_ROW) {
    if ((size_t)t.count==capacity) {
      if (capacity>=SIZE_MAX/(2*sizeof *t.keys) || capacity>=16777216) { rc=SQLITE_TOOBIG; break; }
      capacity=capacity ? capacity*2 : 256;
      RFEventRef *grown=realloc(t.keys,capacity*sizeof *t.keys);
      if (!grown) { rc=SQLITE_NOMEM; break; }
      t.keys=grown;
    }
    int64_t ms=sqlite3_column_int64(q,1);
    if (ms>0) {
      if (!t.start) t.dated_start=t.count;
      t.dated_end=t.count+1;
      if (!t.start || ms<t.start) t.start=ms;
      if (ms>t.end) t.end=ms;
    }
    t.keys[t.count++]=(RFEventRef){ms,sqlite3_column_int64(q,0)};
    rc=SQLITE_OK;
  }
  rc=finish(q,rc);
  if (rc!=SQLITE_OK) { free(t.keys); return rc; }
  for (long j=t.dated_start;j<t.dated_end;j++) {
    int i=(int)(RF_TIME_BINS*((double)t.keys[j].stamp-t.start)/((double)t.end-t.start+1));
    if (i>=0 && i<RF_TIME_BINS && ++t.bins[i]>t.peak) t.peak=t.bins[i];
  }
  free(out->keys);
  *out=t;
  return SQLITE_OK;
}

static long stream_find(const RFFloorTimeline *t,sqlite3_stmt *q)
{
  if (sqlite3_step(q)!=SQLITE_ROW) return -1;
  int64_t row=sqlite3_column_int64(q,0);
  for (long i=0;i<t->count;i++) if (t->keys[i].rowid==row) return i;
  return -1;
}
long rf_group_position(RFStore *store,const RFFloorTimeline *t,const char *thread,const char *id)
{
  sqlite3_stmt *q=NULL;
  long pos=-1;
  const char *slash=strchr(id,'/');
  if (sqlite3_prepare_v2(store->db,"SELECT rowid FROM entries WHERE module=2 AND thread=?1 AND id=?2",-1,&q,NULL)==SQLITE_OK &&
      sqlite3_bind_text(q,1,slash ? id : thread,slash ? (int)(slash-id) : -1,SQLITE_STATIC)==SQLITE_OK &&
      BIND_TEXT(q,2,slash ? slash+1 : id)==SQLITE_OK) pos=stream_find(t,q);
  sqlite3_finalize(q);
  return pos;
}
long rf_group_part(RFStore *store,const RFFloorTimeline *t,const char *owner,int64_t line,const char *part)
{
  sqlite3_stmt *q=NULL;
  long pos=-1;
  if (*part && sqlite3_prepare_v2(store->db,"SELECT rowid FROM entries WHERE module=2 AND thread=?1 AND time=?2 AND source_part=?3",-1,&q,NULL)==SQLITE_OK &&
      BIND_TEXT(q,1,owner)==SQLITE_OK && sqlite3_bind_int64(q,2,line)==SQLITE_OK && BIND_TEXT(q,3,part)==SQLITE_OK) pos=stream_find(t,q);
  sqlite3_finalize(q);
  return pos;
}
/* Only the child's own report qualifies, not a grandchild's return. */
long rf_group_endpoint(RFStore *store,const RFFloorTimeline *t,const char *thread,int report)
{
  sqlite3_stmt *q=NULL;
  long pos=-1;
  if (sqlite3_prepare_v2(store->db,"SELECT rowid FROM entries WHERE module=2 AND thread=?1 "
      "AND card=?2 AND agent_ref='' ORDER BY time DESC,id DESC LIMIT 1",-1,&q,NULL)==SQLITE_OK &&
      BIND_TEXT(q,1,thread)==SQLITE_OK && BIND_TEXT(q,2,report ? "report" : "goal")==SQLITE_OK)
    pos=stream_find(t,q);
  sqlite3_finalize(q);
  return pos;
}

long rf_group_seek(const RFFloorTimeline *t,int64_t stamp)
{
  if (!t->peak) return -1;
  if (stamp<t->start) stamp=t->start;
  if (stamp>t->end) stamp=t->end;
  long lo=t->dated_start,hi=t->dated_end;
  while (lo<hi) {
    long mid=lo+(hi-lo)/2;
    if (t->newest ? t->keys[mid].stamp>=stamp : t->keys[mid].stamp<stamp) lo=mid+1;
    else hi=mid;
  }
  if (t->newest) {
    --lo;
    long end=lo;
    lo=t->dated_start;
    while (lo<end) {
      long mid=lo+(end-lo)/2;
      if (t->keys[mid].stamp>t->keys[end].stamp) lo=mid+1;
      else end=mid;
    }
  }
  return lo;
}

int rf_group_window(RFStore *store,const RFFloorTimeline *t,const char *thread,long offset,RFEntry *rows,size_t limit,size_t *count)
{
  *count=0;
  if (!limit || limit>RF_PAGE_MAX || offset<0) return SQLITE_RANGE;
  if (offset>=t->count) return SQLITE_OK;
  if ((long)limit>t->count-offset) limit=(size_t)(t->count-offset);
  char sql[2048]="WITH page(n,rid) AS (VALUES";
  size_t used=strlen(sql);
  for (size_t i=0;i<limit;i++) used+=(size_t)snprintf(sql+used,sizeof sql-used,"%s(%d,?)",i ? "," : "",(int)i);
  const char *tail=") SELECT e.time,CASE WHEN e.thread=? THEN e.id ELSE e.thread||'/'||e.id END,e.author,"
    "CASE WHEN m.redacted THEN '[Message redacted]' ELSE e.body END,"
    "e.card,e.context,e.occurred_ms,e.failed,e.thread,s.m_kind,s.m_agent,m.redacted,e.actor,e.agent_ref,e.source_part,"
    "CASE WHEN e.card='goal' THEN (SELECT m_agent FROM sessions WHERE key=s.m_parent AND m_request=s.m_request AND m_run=s.m_run) END,"
    "CASE WHEN e.card IN ('spawn','report') AND e.agent_ref!='' THEN ("
    "SELECT min(c.key) FROM floor_lines f INDEXED BY floor_delegates JOIN sessions c ON c.key=f.target "
    "WHERE f.owner=e.thread AND f.section=9 AND c.m_parent=e.thread AND c.m_agent=e.agent_ref "
    "AND c.m_run=s.m_run AND c.m_request=s.m_request AND c.is_root=0 AND (s.m_run!='' OR s.m_request!='') "
    "AND NOT EXISTS(SELECT 1 FROM floor_view v WHERE v.id=c.key AND v.tip!=0) HAVING count(DISTINCT c.key)=1) END "
    "FROM page p CROSS JOIN entries e ON e.rowid=p.rid AND e.module=2 "
    ENTRY_META " LEFT JOIN sessions s ON s.key=e.thread ORDER BY p.n";
  if (strlen(tail)>=sizeof sql-used) return SQLITE_TOOBIG;
  strcpy(sql+used,tail);
  sqlite3_stmt *q=NULL;
  int rc=sqlite3_prepare_v2(store->db,sql,-1,&q,NULL);
  for (size_t i=0;rc==SQLITE_OK && i<limit;i++) rc=sqlite3_bind_int64(q,(int)i+1,t->keys[t->count-offset-1-(long)i].rowid);
  if (rc==SQLITE_OK) rc=BIND_TEXT(q,(int)limit+1,thread);
  while (rc==SQLITE_OK && (rc=sqlite3_step(q))==SQLITE_ROW) {
    RFEntry *e=rows+*count;
    memset(e,0,sizeof *e);
    rc=key(q,&e->key,e->id);
    if (rc==SQLITE_OK) rc=copy_column(q,2,e->author,sizeof e->author);
    e->redacted=sqlite3_column_int(q,11);
    if (rc==SQLITE_OK) rc=entry_preview(q,e);
    if (rc==SQLITE_OK) rc=copy_column(q,4,e->card,sizeof e->card);
    if (rc==SQLITE_OK) rc=copy_column(q,5,e->context,sizeof e->context);
    e->occurred_ms=sqlite3_column_int64(q,6);
    e->failed=sqlite3_column_int(q,7);
    const char *owner=(const char *)sqlite3_column_text(q,8);
    if (!owner) { rc=SQLITE_NOMEM; break; }
    if (rc==SQLITE_OK && strcmp(owner,thread)) rc=copy_column(q,8,e->origin,sizeof e->origin);
    if (rc==SQLITE_OK) rc=copy_column(q,12,e->actor,sizeof e->actor);
    if (rc==SQLITE_OK) rc=copy_column(q,13,e->agent_ref,sizeof e->agent_ref);
    if (rc==SQLITE_OK) rc=copy_column(q,14,e->part,sizeof e->part);
    if (rc==SQLITE_OK && (!strcmp(e->card,"spawn") || (!strcmp(e->card,"report") && *e->agent_ref))) {
      strcpy(e->delegate,e->agent_ref);
      rc=copy_opt_column(q,16,e->delegate_key,sizeof e->delegate_key);
      if (!strcmp(e->card,"spawn")) e->agent_ref[0]=0;
      strcpy(e->actor,"agent");
    }
    if (rc==SQLITE_OK && sqlite3_column_type(q,15)==SQLITE_TEXT) {
      rc=copy_column(q,15,e->agent_ref,sizeof e->agent_ref);
      strcpy(e->actor,"agent");
      strcpy(e->author,"Assignment");
    }
    if (rc==SQLITE_OK && !*e->agent_ref) rc=copy_opt_column(q,10,e->agent_ref,sizeof e->agent_ref);
    if (rc==SQLITE_OK) rc=copy_opt_column(q,9,e->speaker,sizeof e->speaker);
    if (rc==SQLITE_OK) ++*count;
  }
  rc=finish(q,rc);
  if (rc==SQLITE_OK && *count!=limit) rc=SQLITE_ABORT;
  if (rc==SQLITE_OK) rc=floor_preview_page(store,thread,rows,*count);
  for (size_t i=0;rc==SQLITE_OK && i<*count;i++) {
    RFEntry *e=rows+i;
    if (!strcmp(e->card,"thinking") && !*e->part && !e->redacted) {
      e->doc_state=RF_DOC_STALE;
      strcpy(e->text,"Thinking · Text Omitted");
      strcpy(e->preview,e->text);
    }
  }
  return rc;
}
// @relation(RF-SW-HELM-021, RF-SW-HELM-023, scope=range_end)
#endif
