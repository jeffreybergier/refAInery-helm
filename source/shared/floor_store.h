#include "floor_operator.h"

/* Projection rows describe cached content, not user intent. Seed legacy tier
 * once, before a link or inherited presentation replaces that projection. */
int rf_floor_save_preferences(RFStore *store,const char *key,int tier,int newest,int errors)
{
  sqlite3_stmt *q=NULL;
  const char *sql="INSERT INTO floor_preferences VALUES(?1,coalesce(nullif(?2,0),"
    "(SELECT tier FROM noc_transcripts WHERE id=?1),2),max(?3,0),max(?4,0)) "
    "ON CONFLICT(id) DO UPDATE SET tier=coalesce(nullif(?2,0),tier),"
    "newest=CASE WHEN ?3<0 THEN newest ELSE ?3 END,errors=CASE WHEN ?4<0 THEN errors ELSE ?4 END "
    "WHERE ?2>0 OR ?3>=0 OR ?4>=0";
  int ok=sqlite3_prepare_v2(store->db,sql,-1,&q,NULL)==SQLITE_OK && BIND_TEXT(q,1,key)==SQLITE_OK &&
    sqlite3_bind_int(q,2,tier)==SQLITE_OK && sqlite3_bind_int(q,3,newest)==SQLITE_OK &&
    sqlite3_bind_int(q,4,errors)==SQLITE_OK && sqlite3_step(q)==SQLITE_DONE;
  sqlite3_finalize(q);
  return ok;
}

RFFloorPreferences rf_floor_preferences(RFStore *store,const char *key)
{
  RFFloorPreferences p={.tier=2};
  sqlite3_stmt *q=NULL;
  if (sqlite3_prepare_v2(store->db,"SELECT tier,newest,errors FROM floor_preferences WHERE id=?1 "
      "UNION ALL SELECT tier,0,0 FROM noc_transcripts WHERE id=?1 LIMIT 1",-1,&q,NULL)==SQLITE_OK &&
      BIND_TEXT(q,1,key)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW) {
    int tier=sqlite3_column_int(q,0);
    if (tier>=1 && tier<=4) p.tier=tier;
    p.newest=sqlite3_column_int(q,1)==1;
    p.errors=sqlite3_column_int(q,2)==1;
  }
  sqlite3_finalize(q);
  return p;
}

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
    "CASE WHEN s.is_root THEN coalesce(r.status,nullif(s.j_status,''),s.m_status) ELSE s.m_status END,"
    "s.is_root AND EXISTS(SELECT 1 FROM sessions c WHERE c.m_request=s.m_request AND c.m_run=s.m_run AND c.unread),"
    "(SELECT parent.key FROM sessions parent WHERE parent.key=s.m_parent AND parent.m_run=s.m_run "
    "AND parent.m_request=s.m_request AND parent.key!=s.key) "
    "FROM (SELECT ?1 AS id) x LEFT JOIN sessions s ON s.key=x.id "
    "LEFT JOIN floor_view v ON v.id=x.id LEFT JOIN noc_targets t ON t.module=2 AND t.id=x.id "
    "LEFT JOIN requests r ON r.id=coalesce(s.m_request,x.id) AND (s.key IS NULL OR r.run=s.m_run) "
    "LEFT JOIN floor_live l ON l.id=r.id AND l.run=r.run AND l.checked BETWEEN strftime('%s','now')-30 AND strftime('%s','now')+1";
  if (sqlite3_prepare_v2(store->db,sql,-1,&q,NULL)==SQLITE_OK && BIND_TEXT(q,1,selection)==SQLITE_OK &&
      sqlite3_step(q)==SQLITE_ROW) {
    a.tip=sqlite3_column_int(q,0); a.hide_errors=sqlite3_column_type(q,1)==SQLITE_NULL ? sqlite3_column_type(q,4)!=SQLITE_NULL && sqlite3_column_bytes(q,4)>0 : sqlite3_column_int(q,1); a.usage=sqlite3_column_int(q,2);
    int job=sqlite3_column_type(q,3)==SQLITE_NULL && !strncmp(selection,"request-",8);
    if (job && strlen(selection)<sizeof a.request) strcpy(a.request,selection);
    else if (copy_column(q,3,a.request,sizeof a.request)!=SQLITE_OK) a.request[0]=0;
    int agent=copy_column(q,4,a.agent,sizeof a.agent)==SQLITE_OK && !strncmp(a.agent,"agent-",6);
    int root=job || sqlite3_column_int(q,5);
    const char *state=(const char *)sqlite3_column_text(q,6), *status=(const char *)sqlite3_column_text(q,7);
    int active=!a.tip && *a.request && status && !sqlite3_column_int(q,8);
    int running=active && !strcmp(status,"running");
    a.cancel=root && active && rf_floor_cancel_status(status);
    a.wrap=root && running && sqlite3_column_int(q,10);
    state=rf_floor_agent_status(state);
    a.steer=running && sqlite3_column_int(q,9) && agent &&
      (!strcmp(state,"queued") || !strcmp(state,"running") || !strcmp(state,"waiting"));
    int writable=!a.tip && sqlite3_column_int(q,13) && !sqlite3_column_int(q,14);
    a.retention=sqlite3_column_type(q,15)!=SQLITE_NULL;
    a.keep=sqlite3_column_int(q,15);
    a.deadline=sqlite3_column_int64(q,16);
    a.removed=!job && sqlite3_column_int(q,17);
    if (sqlite3_column_type(q,18)!=SQLITE_NULL)
      sqlite3_snprintf(sizeof a.title,a.title,"%!.128s",sqlite3_column_text(q,18));
    if (!a.tip && !root && agent) sqlite3_snprintf(sizeof a.status,a.status,"%s",state);
    else if (!a.tip) (void)copy_opt_column(q,19,a.status,sizeof a.status);
    a.root=root;
    a.goal_unread=sqlite3_column_int(q,20);
    (void)copy_opt_column(q,21,a.parent,sizeof a.parent);
    a.reply=root && writable && sqlite3_column_int(q,11);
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
