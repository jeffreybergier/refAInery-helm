/* Included by noc_sync.c. The profile database scopes every table to one NOC identity.
 * Each catalog lists immutable page keys. Unchanged pages survive process restarts;
 * stale rows remain readable until their mailbox has a complete replacement. */
#include <stdarg.h>
#define MAIL_API "/api/mess/mail/sync"
static int mail_sql(RFStore *db, const char *fmt, ...)
{
  va_list ap;
  va_start(ap,fmt);
  char *query=sqlite3_vmprintf(fmt,ap);
  va_end(ap);
  int ok=query && sql(db,query);
  sqlite3_free(query);
  return ok;
}

static int mail_schema(RFStore *db)
{
  return sql(db,
    "CREATE TABLE IF NOT EXISTS mail_state(revision TEXT PRIMARY KEY);"
    "CREATE TABLE IF NOT EXISTS mail_catalog(a TEXT,f TEXT,title TEXT,role TEXT,PRIMARY KEY(a,f));"
    "DELETE FROM mail_state WHERE EXISTS(SELECT 1 FROM mail_catalog WHERE f='' AND role='Mailboxes');"
    "CREATE TABLE IF NOT EXISTS mail_ack(page TEXT,id TEXT,state INTEGER,until INTEGER,PRIMARY KEY(page,id));"
    "DELETE FROM mail_ack WHERE until<=strftime('%s','now');"
    "CREATE TABLE IF NOT EXISTS mail_pages(k TEXT PRIMARY KEY,a TEXT,f TEXT,pos INTEGER,archive INTEGER,ready INTEGER DEFAULT 0,old INTEGER DEFAULT 0);"
    "CREATE INDEX IF NOT EXISTS mail_scope ON mail_pages(a,f,old,pos);"
    "CREATE TABLE IF NOT EXISTS mail_items(page TEXT,id TEXT,title TEXT,subtitle TEXT,ref TEXT,hydrate INTEGER,retry INTEGER DEFAULT 0,PRIMARY KEY(page,id));"
    "CREATE INDEX IF NOT EXISTS mail_refs ON mail_items(ref);"
    "CREATE TABLE IF NOT EXISTS mail_bodies(ref TEXT PRIMARY KEY,body TEXT,html TEXT,bytes INTEGER);");
}

static int mail_prune(RFStore *db)
{
  return sql(db,"DELETE FROM mail_pages AS p WHERE old=1 AND NOT EXISTS(SELECT 1 FROM mail_pages n "
    "WHERE n.a=p.a AND n.f=p.f AND n.old=0 AND n.archive=0 AND n.ready=0);"
    /* Archive reads are opportunistic: retain at most 500 extra 100-row pages. */
    "UPDATE mail_pages SET ready=0 WHERE k IN (SELECT k FROM mail_pages WHERE archive=1 AND ready=1 "
    "ORDER BY (SELECT max(rowid) FROM mail_items WHERE page=k) DESC LIMIT -1 OFFSET 500);"
    "DELETE FROM mail_items WHERE page NOT IN (SELECT k FROM mail_pages WHERE ready=1);"
    "DELETE FROM mail_bodies WHERE ref NOT IN (SELECT ref FROM mail_items);");
}

static int mail_manifest(RFStore *db,const cJSON *doc)
{
  const cJSON *accounts=get(doc,"accounts"), *account, *folder, *page;
  const char *rev=str(doc,"revision");
  if (!key_ok(rev) || !cJSON_IsArray(accounts) || !sql(db,"DELETE FROM mail_catalog;DELETE FROM mail_state;UPDATE mail_pages SET old=1")) return 0;
  cJSON_ArrayForEach(account,accounts) {
    const char *a=str_or(account,"name");
    const cJSON *folders=get(account,"folders");
    if (!*a || strlen(a)>=RF_ID_SIZE || (!cJSON_IsArray(folders) && !cJSON_IsFalse(get(account,"local"))) ||
        !mail_sql(db,"INSERT INTO mail_catalog VALUES(%Q,'',%Q,%Q)",a,a,cJSON_IsTrue(get(account,"local")) ? "local" : "remote")) return 0;
    cJSON_ArrayForEach(folder,folders) {
      const char *f=str_or(folder,"id");
      const cJSON *pages=get(folder,"pages");
      if (!*f || strlen(f)>=RF_ID_SIZE || !str(folder,"name") || !cJSON_IsArray(pages) ||
          !mail_sql(db,"INSERT INTO mail_catalog VALUES(%Q,%Q,%Q,%Q)",a,f,str(folder,"name"),str_or(folder,"role"))) return 0;
      int pos=0;
      cJSON_ArrayForEach(page,pages) {
        const char *k=str(page,"key");
        if (!key_ok(k) || !cJSON_IsBool(get(page,"archive")) ||
            !mail_sql(db,"INSERT INTO mail_pages(k,a,f,pos,archive) VALUES(%Q,%Q,%Q,%d,%d) "
              "ON CONFLICT(k) DO UPDATE SET old=0,pos=excluded.pos,archive=excluded.archive "
              "WHERE old=1 AND a=excluded.a AND f=excluded.f",k,a,f,pos++,cJSON_IsTrue(get(page,"archive"))) ||
            !sqlite3_changes(db->db)) return 0;
      }
    }
  }
  return mail_sql(db,"INSERT INTO mail_state VALUES(%Q)",rev) && mail_prune(db);
}

static int mail_page(RFStore *db,const cJSON *doc,const char *key)
{
  const cJSON *rows=get(doc,"messages"), *row;
  if (!cJSON_IsArray(rows) || !rows->child || cJSON_GetArraySize(rows)>100) return 0;
  cJSON_ArrayForEach(row,rows) {
    const char *id=str_or(row,"id"), *title=str_or(row,"subject"), *ref=str(row,"ref");
    char sub[RF_TITLE_SIZE];
    sqlite3_snprintf(sizeof sub,sub,"%s%.10s  %!.120s",cJSON_IsTrue(get(row,"seen"))?"":"Unread  ",str_or(row,"date"),mail_sender(row));
    if (!*id || strlen(id)>=RF_ID_SIZE || !key_ok(ref) || !cJSON_IsBool(get(row,"hydrate")) ||
        !mail_sql(db,"INSERT INTO mail_items(page,id,title,subtitle,ref,hydrate) VALUES(%Q,%Q,%Q,%Q,%Q,%d)",
          key,id,*title?title:"(No subject)",sub,ref,cJSON_IsTrue(get(row,"hydrate")))) return 0;
  }
  return mail_sql(db,"UPDATE mail_pages SET ready=1 WHERE k=%Q AND ready=0 AND old=0",key) && sqlite3_changes(db->db) && mail_prune(db);
}

static int mail_bodies(RFStore *db,const cJSON *doc,const char *refs)
{
  const cJSON *rows=get(doc,"bodies"), *row;
  if (!cJSON_IsArray(rows) || !rows->child) return 0;
  cJSON_ArrayForEach(row,rows) {
    const char *ref=str(row,"ref"), *text=str(row,"text"), *html=str(row,"html");
    if (!key_ok(ref) || strncmp(refs,ref,64)) return 0;
    refs+=64;
    if (*refs==',') ++refs;
    if (cJSON_IsTrue(get(row,"pending"))) {
      if (!mail_sql(db,"UPDATE mail_items SET retry=strftime('%%s','now')+600 WHERE ref=%Q",ref)) return 0;
    } else if (!text || !html || !mail_sql(db,"INSERT OR REPLACE INTO mail_bodies VALUES(%Q,%Q,%Q,%d)",
      ref,text,html,(int)(strlen(text)+strlen(html)))) return 0;
  }
  return 1;
}

/* The rolling working set is pinned. Outside it, retain the newest 256 MiB of
 * downloaded content; a change of policy never evicts current bodies. */
static int mail_trim(RFStore *db)
{
  return sql(db,"DELETE FROM mail_bodies WHERE rowid IN (SELECT id FROM (SELECT b.rowid id,"
    "sum(b.bytes) OVER(ORDER BY b.rowid DESC) total FROM mail_bodies b WHERE NOT EXISTS "
    "(SELECT 1 FROM mail_items i WHERE i.ref=b.ref AND i.hydrate=1)) WHERE total>268435456)");
}

static char *mail_scalar(RFStore *db,const char *query)
{
  sqlite3_stmt *s=NULL;
  char *value=NULL;
  if (sqlite3_prepare_v2(db->db,query,-1,&s,NULL)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_text(s,0))
    value=sqlite3_mprintf("%s",sqlite3_column_text(s,0));
  sqlite3_finalize(s);
  return value;
}

static int mail_fetch(RFStore *db,const RFNoc *noc,const char *page,const char *refs,const char *since)
{
  char *path=page ? sqlite3_mprintf(MAIL_API "?page=%s",page) : refs ? sqlite3_mprintf(MAIL_API "?bodies=%s",refs) :
    sqlite3_mprintf(MAIL_API "%s%s",since?"?since=":"",since?since:"");
  cJSON *doc=path ? json_get(noc,path) : NULL;
  sqlite3_free(path);
  int result=-1;
  if (doc && since && cJSON_IsTrue(get(doc,"unchanged"))) result=0;
  else if (doc && rf_store_begin(db)==SQLITE_OK) {
    int ok=page ? mail_page(db,doc,page) : refs ? mail_bodies(db,doc,refs) : mail_manifest(db,doc);
    if (ok && (!refs || strlen(refs)==64)) ok=mail_trim(db);
    if (finish(db,ok)) result=refs ? 1 : 2;
  }
  cJSON_Delete(doc);
  return result;
}

int rf_mail_step(const RFNoc *noc,RFStore *db,int manifest)
{
  if (manifest && !mail_schema(db)) return -1;
  char *since=manifest ? mail_scalar(db,"SELECT revision FROM mail_state") : NULL;
  char *page=manifest ? NULL : mail_scalar(db,"SELECT k FROM mail_pages JOIN mail_catalog USING(a,f) "
    "WHERE old=0 AND ready=0 AND archive=0 ORDER BY pos,role='inbox' DESC,mail_pages.rowid LIMIT 1");
  char *refs=manifest || page ? NULL : mail_scalar(db,"SELECT group_concat(ref) FROM (SELECT i.ref FROM mail_items i "
    "JOIN mail_pages p ON p.k=i.page LEFT JOIN mail_bodies b USING(ref) WHERE b.ref IS NULL AND i.hydrate=1 "
    "AND p.old=0 AND i.retry<=CAST(strftime('%s','now') AS INTEGER) ORDER BY i.rowid LIMIT 16)");
  int result=manifest || page || refs ? mail_fetch(db,noc,page,refs,since) : 0;
  sqlite3_free(page); sqlite3_free(refs); sqlite3_free(since);
  return result;
}

/* A prepared projection has the same three columns as the legacy on-demand reply.
 * No network, schema writes or JSON decoding on the UI thread. */
sqlite3_stmt *rf_mail_cached(RFStore *db,const RFMailQuery *q)
{
  char *query=NULL;
  sqlite3_stmt *s=NULL;
  if (q->kind==MAIL_ACCOUNTS) query=sqlite3_mprintf("SELECT a,title,CASE role WHEN 'local' THEN 'Mailboxes' ELSE 'Read only' END,role='local' FROM mail_catalog WHERE f='' ORDER BY rowid");
  if (q->kind==MAIL_FOLDERS) query=sqlite3_mprintf("SELECT f,title,role FROM mail_catalog WHERE a=%Q AND f!='' ORDER BY role='inbox' DESC,rowid",q->account);
  /* Reader projections return subject, plain body and envelope details separately. */
  if (q->kind==MAIL_READ) query=sqlite3_mprintf("SELECT i.title,"
    "CASE WHEN b.body='' AND b.html!='' THEN 'HTML only — open in NOC Mail' ELSE b.body END,i.subtitle "
    "FROM mail_pages p JOIN mail_items i ON i.page=p.k JOIN mail_bodies b USING(ref) "
    "WHERE p.a=%Q AND p.f=%Q AND i.id=%Q ORDER BY p.old LIMIT 1",q->account,q->folder,q->key);
  if (q->kind==MAIL_LIST && (!*q->key || (q->key[0]=='@' && key_ok(q->key+1)))) {
    query=sqlite3_mprintf("WITH cur AS (SELECT * FROM mail_pages WHERE a=%Q AND f=%Q AND ready=1 AND "
      "((%Q='' AND pos=0) OR k=substr(%Q,2)) ORDER BY old LIMIT 1) "
      "SELECT i.id,i.title,CASE ack.state WHEN 1 THEN CASE WHEN substr(i.subtitle,1,8)='Unread  ' THEN substr(i.subtitle,9) ELSE i.subtitle END "
      "WHEN 0 THEN CASE WHEN substr(i.subtitle,1,8)='Unread  ' THEN i.subtitle ELSE 'Unread  '||i.subtitle END ELSE i.subtitle END AS subtitle,"
      "i.rowid AS n FROM mail_items i JOIN cur ON i.page=cur.k LEFT JOIN mail_ack ack ON ack.page=i.page AND ack.id=i.id "
      "AND ack.until>strftime('%%s','now') WHERE coalesce(ack.state,0)!=2 "
      "UNION ALL SELECT coalesce('@'||p.k,''),NULL,NULL,9223372036854775807 FROM cur c LEFT JOIN mail_pages p "
      "ON p.a=c.a AND p.f=c.f AND p.old=c.old AND p.pos=c.pos+1 "
      "UNION ALL SELECT coalesce('@'||p.k,''),NULL,NULL,0 FROM mail_catalog m LEFT JOIN mail_pages p "
      "ON p.a=m.a AND p.f=m.f AND p.pos=0 AND p.old=0 WHERE m.a=%Q AND m.f=%Q AND m.f!='' AND %Q='' "
      "AND (p.k IS NULL OR (p.archive=1 AND p.ready=0)) AND NOT EXISTS(SELECT 1 FROM cur) ORDER BY n",
      q->account,q->folder,q->key,q->key,q->account,q->folder,q->key);
  }
  if (query) sqlite3_prepare_v2(db->db,query,-1,&s,NULL);
  sqlite3_free(query);
  return s;
}
