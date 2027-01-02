#include "floor_operator.h"

RFFloorAccess rf_floor_access(RFStore *store,const char *selection)
{
  RFFloorAccess a={0};
  sqlite3_stmt *q=NULL;
  /* Use the current instance, not an old transcript from a prior run of
   * the same request. A missing state response grants no live commands. */
  const char *sql="SELECT v.tip,v.hide_errors,v.usage,s.m_request,s.m_agent,s.is_root,"
    "s.m_status,r.status,r.j_cancel OR coalesce(s.j_cancel,0),l.steer,l.wrap,v.reply,v.prompt,t.enabled,"
    "EXISTS(SELECT 1 FROM requests WHERE id=s.m_request),s.keep,s.deadline,s.key IS NULL,"
    "CASE WHEN s.is_root=0 THEN s.title ELSE coalesce(nullif(r.goal,''),s.title) END,"
    "s.m_spawned,s.m_done,CASE WHEN s.is_root THEN coalesce(r.status,nullif(s.j_status,''),s.m_status) ELSE s.m_status END "
    "FROM (SELECT ?1 AS id) x LEFT JOIN sessions s ON s.key=x.id "
    "LEFT JOIN floor_view v ON v.id=x.id LEFT JOIN noc_targets t ON t.module=2 AND t.id=x.id "
    "LEFT JOIN requests r ON r.id=coalesce(s.m_request,x.id) AND (s.key IS NULL OR r.run=s.m_run) "
    "LEFT JOIN floor_live l ON l.id=r.id AND l.run=r.run AND l.checked BETWEEN strftime('%s','now')-30 AND strftime('%s','now')+1";
  if (sqlite3_prepare_v2(store->db,sql,-1,&q,NULL)==SQLITE_OK && BIND_TEXT(q,1,selection)==SQLITE_OK &&
      sqlite3_step(q)==SQLITE_ROW) {
    a.tip=sqlite3_column_int(q,0); a.hide_errors=sqlite3_column_int(q,1); a.usage=sqlite3_column_int(q,2);
    int job=sqlite3_column_type(q,3)==SQLITE_NULL && !strncmp(selection,"request-",8);
    if (job && strlen(selection)<sizeof a.request) strcpy(a.request,selection);
    else if (copy_column(q,3,a.request,sizeof a.request)!=SQLITE_OK) a.request[0]=0;
    int agent=copy_column(q,4,a.agent,sizeof a.agent)==SQLITE_OK && !strncmp(a.agent,"agent-",6);
    int root=job || sqlite3_column_int(q,5);
    const char *state=(const char *)sqlite3_column_text(q,6), *status=(const char *)sqlite3_column_text(q,7);
    int active=!a.tip && *a.request && status && !sqlite3_column_int(q,8);
    int running=active && !strcmp(status,"running");
    a.cancel=root && active && (running || !strcmp(status,"queued") || !strcmp(status,"starting"));
    a.wrap=root && running && sqlite3_column_int(q,10);
    a.steer=running && sqlite3_column_int(q,9) && agent && state &&
      (!strcmp(state,"staged") || !strcmp(state,"ready") || !strcmp(state,"running") || !strcmp(state,"waiting"));
    int writable=!a.tip && sqlite3_column_int(q,13) && !sqlite3_column_int(q,14);
    a.retention=sqlite3_column_type(q,15)!=SQLITE_NULL;
    a.keep=sqlite3_column_int(q,15);
    a.deadline=sqlite3_column_int64(q,16);
    a.removed=!job && sqlite3_column_int(q,17);
    if (sqlite3_column_type(q,18)!=SQLITE_NULL)
      sqlite3_snprintf(sizeof a.title,a.title,"%!.128s",sqlite3_column_text(q,18));
    if (!a.tip) {
      a.spawned=sqlite3_column_int(q,19);
      a.done=sqlite3_column_int(q,20);
      (void)copy_opt_column(q,21,a.status,sizeof a.status);
    }
    a.reply=writable && sqlite3_column_int(q,11);
    a.prompt=writable && !*a.request && sqlite3_column_int(q,12);
  }
  sqlite3_finalize(q);
  return a;
}

void rf_floor_lines(RFStore *store,const char *owner,RFFloorPanel *p)
{
  sqlite3_stmt *q=NULL;
  p->count=p->total=0;
  const char *sql="SELECT n,title,detail,action,value,target,"
    "(SELECT max(n) FROM floor_lines WHERE owner=?1 AND section=?2) "
    "FROM floor_lines WHERE owner=?1 AND section=?2 AND n>?3 ORDER BY n LIMIT ?4";
  if (sqlite3_prepare_v2(store->db,sql,-1,&q,NULL)==SQLITE_OK && BIND_TEXT(q,1,owner)==SQLITE_OK &&
      sqlite3_bind_int(q,2,p->section)==SQLITE_OK && sqlite3_bind_int(q,3,p->first)==SQLITE_OK &&
      sqlite3_bind_int(q,4,FLOOR_WINDOW)==SQLITE_OK) {
    while (p->count<FLOOR_WINDOW && sqlite3_step(q)==SQLITE_ROW) {
      RFFloorLine *r=&p->rows[p->count++];
      p->total=sqlite3_column_int(q,6);
      *r=(RFFloorLine){.action=sqlite3_column_int(q,3),.value=sqlite3_column_int(q,4)};
      if (copy_column(q,1,r->title,sizeof r->title)!=SQLITE_OK || copy_column(q,2,r->detail,sizeof r->detail)!=SQLITE_OK ||
          copy_column(q,5,r->key,sizeof r->key)!=SQLITE_OK) { p->failed=1; p->count=0; break; }
    }
  }
  sqlite3_finalize(q);
  if (!p->count && p->first) { p->first=0; rf_floor_lines(store,owner,p); }
}
