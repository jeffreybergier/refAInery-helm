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
    "CREATE TABLE IF NOT EXISTS mail_parts(a TEXT,f TEXT,id TEXT,ref TEXT,parts TEXT,PRIMARY KEY(a,f,id));"
    "CREATE TRIGGER IF NOT EXISTS mail_parts_remove AFTER DELETE ON documents WHEN old.module=4 BEGIN "
    "DELETE FROM mail_parts WHERE a=old.owner AND f=old.box AND id=old.id; END;"
    "CREATE TABLE IF NOT EXISTS mail_thread_members(a TEXT,root TEXT,pos INTEGER,f TEXT,id TEXT,PRIMARY KEY(a,root,pos));"
    /* A pre-counts client could save the same revision without projecting its
     * totals. Retire only that cursor; keep offline pages until reconciliation. */
    "DROP TABLE IF EXISTS mail_state;"
    "CREATE TABLE IF NOT EXISTS mail_catalog_state(revision TEXT PRIMARY KEY);"
    "CREATE TABLE IF NOT EXISTS mail_catalog(a TEXT,f TEXT,title TEXT,role TEXT,PRIMARY KEY(a,f));"
    "DELETE FROM mail_catalog_state WHERE EXISTS(SELECT 1 FROM mail_catalog WHERE f='' AND role='Mailboxes');"
    "CREATE TABLE IF NOT EXISTS mail_ack(page TEXT,id TEXT,state INTEGER,until INTEGER,PRIMARY KEY(page,id));"
    "DELETE FROM mail_ack WHERE until<=strftime('%s','now');"
    "CREATE TABLE IF NOT EXISTS mail_pages(k TEXT PRIMARY KEY,a TEXT,f TEXT,pos INTEGER,archive INTEGER,ready INTEGER DEFAULT 0,old INTEGER DEFAULT 0);"
    "CREATE INDEX IF NOT EXISTS mail_scope ON mail_pages(a,f,old,pos);"
    "CREATE TABLE IF NOT EXISTS mail_items(page TEXT,id TEXT,title TEXT,subtitle TEXT,ref TEXT,hydrate INTEGER,retry INTEGER DEFAULT 0,PRIMARY KEY(page,id));"
    "CREATE INDEX IF NOT EXISTS mail_refs ON mail_items(ref);"
    "CREATE INDEX IF NOT EXISTS mail_native_id ON mail_items(id,page);"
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
    "DELETE FROM mail_bodies WHERE ref NOT IN (SELECT ref FROM mail_items);"
    "DELETE FROM mail_thread_members WHERE a NOT IN (SELECT a FROM mail_catalog WHERE f='' AND role='local');"
    "DELETE FROM documents WHERE module=4 AND (owner NOT IN (SELECT a FROM mail_catalog) OR "
    "(ref!='' AND NOT EXISTS(SELECT 1 FROM mail_items i JOIN mail_pages p ON p.k=i.page "
    "WHERE i.ref=documents.ref AND p.a=owner AND p.f=box AND i.id=documents.id)));");
}

static int mail_manifest(RFStore *db,const cJSON *doc)
{
  const cJSON *accounts=get(doc,"accounts"), *account, *folder, *page;
  const char *rev=str(doc,"revision");
  if (strcmp(str_or(doc,"profile"),"rf-md-1") || !key_ok(rev) || !cJSON_IsArray(accounts) || !sql(db,"DELETE FROM mail_catalog;DELETE FROM mail_counts;DELETE FROM mail_catalog_state;UPDATE mail_pages SET old=1")) return 0;
  cJSON_ArrayForEach(account,accounts) {
    const char *a=str_or(account,"name"), *label=str_or(account,"displayName");
    const cJSON *folders=get(account,"folders");
    if (!*a || strlen(a)>=RF_ID_SIZE || (!cJSON_IsArray(folders) && !cJSON_IsFalse(get(account,"local"))) ||
        !mail_sql(db,"INSERT INTO mail_catalog VALUES(%Q,'',%Q,%Q)",a,*label ? label : a,cJSON_IsTrue(get(account,"local")) ? "local" : "remote")) return 0;
    cJSON_ArrayForEach(folder,folders) {
      const char *f=str_or(folder,"id");
      const cJSON *pages=get(folder,"pages");
      if (!*f || strlen(f)>=RF_ID_SIZE || !str(folder,"name") || !cJSON_IsArray(pages) ||
          !mail_sql(db,"INSERT INTO mail_catalog VALUES(%Q,%Q,%Q,%Q)",a,f,str(folder,"name"),str_or(folder,"role"))) return 0;
      const cJSON *unread=get(folder,"unread");
      if (unread && (!cJSON_IsNumber(unread) || unread->valueint<0 || unread->valuedouble!=unread->valueint ||
          !mail_sql(db,"INSERT INTO mail_counts VALUES(%Q,%Q,%d)",a,f,unread->valueint))) return 0;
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
  return mail_sql(db,"INSERT INTO mail_catalog_state VALUES(%Q)",rev) && mail_prune(db);
}

static int mail_page(RFStore *db,const cJSON *doc,const char *key)
{
  const cJSON *rows=get(doc,"messages"), *row;
  if (!cJSON_IsArray(rows) || !rows->child || cJSON_GetArraySize(rows)>100) return 0;
  cJSON_ArrayForEach(row,rows) {
    const char *id=str_or(row,"id"), *title=str_or(row,"subject"), *ref=str(row,"ref");
    char sub[RF_TITLE_SIZE];
    mail_subtitle(sub,row);
    if (!*id || strlen(id)>=RF_ID_SIZE || !key_ok(ref) || !cJSON_IsBool(get(row,"hydrate")) ||
        !mail_sql(db,"INSERT INTO mail_items(page,id,title,subtitle,ref,hydrate) VALUES(%Q,%Q,%Q,%Q,%Q,%d)",
          key,id,*title?title:"(No subject)",sub,ref,cJSON_IsTrue(get(row,"hydrate")))) return 0;
  }
  /* Ref changes on profile cutover. Carry only stale literal text across
   * the metadata/body commit gap, never the HTML alternative. */
  if (!mail_sql(db,"INSERT OR IGNORE INTO mail_bodies(ref,body,html,bytes) "
      "SELECT i.ref,CASE WHEN b.body='' AND b.html!='' THEN NULL ELSE b.body END,'',length(CAST(b.body AS BLOB)) "
      "FROM mail_items i JOIN mail_pages p ON p.k=i.page JOIN mail_items previous ON previous.id=i.id "
      "JOIN mail_pages old ON old.k=previous.page AND old.a=p.a AND old.f=p.f AND old.old=1 "
      "JOIN mail_bodies b ON b.ref=previous.ref WHERE i.page=%Q AND i.title=previous.title",key)) return 0;
  return mail_sql(db,"UPDATE mail_pages SET ready=1 WHERE k=%Q AND ready=0 AND old=0",key) &&
    sqlite3_changes(db->db) && mail_prune(db);
}

static char *mail_content(const char *account,const char *folder,const char *id)
{
  char a[3*RF_ID_SIZE],f[3*RF_ID_SIZE],m[3*RF_ID_SIZE];
  if (!encode(a,sizeof a,account) || !encode(f,sizeof f,folder) || !encode(m,sizeof m,id)) return NULL;
  return sqlite3_mprintf("/api/mess/mail/content?account=%s&mailbox=%s&id=%s&format=doc-v1",a,f,m);
}

static int mail_trim(RFStore *db)
{
  return sql(db,"DELETE FROM documents WHERE rowid IN (SELECT n FROM (SELECT d.rowid n,"
    "sum(d.bytes) OVER(ORDER BY d.rowid DESC) total FROM documents d WHERE module=4 AND NOT EXISTS "
    "(SELECT 1 FROM mail_items i WHERE i.ref=d.ref AND i.hydrate=1)) WHERE total>268435456)");
}

static int mail_publish(RFStore *db,const RFMailQuery *q,const char *ref,const cJSON *doc,
                        const char *title,const char *subtitle)
{
  int pending=wire_state(doc)==RF_DOC_PENDING;
  if (*ref && !mail_sql(db,"UPDATE mail_items SET retry=CASE WHEN %d THEN strftime('%%s','now')+600 ELSE 0 END WHERE ref=%Q",
                        pending,ref)) return 0;
  if (pending) {
    /* Keep verified bytes only for this exact placement and revision hint.
     * Stale is local only; a successful retry restores ready even if the
     * provider returns the same revision. */
    if (!mail_sql(db,"UPDATE documents SET state=%d WHERE module=4 AND owner=%Q AND box=%Q AND id=%Q "
        "AND slot=-1 AND profile='rf-md-1' AND ref=%Q AND state IN (%d,%d) AND markdown!=''",
        RF_DOC_STALE,q->account,q->folder,q->key,ref,RF_DOC_READY,RF_DOC_STALE)) return 0;
    if (sqlite3_changes(db->db)) return 1;
    /* A pending placeholder would also shadow the legacy UNION fallback. */
    if (*ref) {
      if (!mail_sql(db,"UPDATE mail_bodies SET html='' WHERE ref=%Q AND body!=''",ref)) return 0;
      if (sqlite3_changes(db->db)) return 1;
    }
  }
  if (!publish_doc(db,DOC_MAIL,q->account,q->key,q->folder,-1,ref,doc,1,title,subtitle)) return 0;
  return !*ref || mail_sql(db,"DELETE FROM mail_bodies WHERE ref=%Q",ref);
}

/* Resolve the sync ref back to its native owner before the first request;
 * never keep a read transaction across continuation I/O. */
typedef struct { RFMailQuery q; char title[RF_TITLE_SIZE],sub[RF_TITLE_SIZE]; } MailOwner;
static int mail_owner(RFStore *db,const char *ref,MailOwner *o)
{
  sqlite3_stmt *s=NULL;
  int ok=sqlite3_prepare_v2(db->db,"SELECT a,f,i.id,i.title,i.subtitle FROM mail_items i "
    "JOIN mail_pages p ON p.k=i.page WHERE i.ref=?1 AND p.old=0 LIMIT 1",-1,&s,NULL)==SQLITE_OK &&
    sqlite3_bind_text(s,1,ref,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW;
  if (ok) {
    const char *v[5];
    for (int i=0;i<5;++i) v[i]=(const char *)sqlite3_column_text(s,i);
    ok=utf8_copy(o->q.account,sizeof o->q.account,v[0]) && utf8_copy(o->q.folder,sizeof o->q.folder,v[1]) &&
       utf8_copy(o->q.key,sizeof o->q.key,v[2]) && utf8_copy(o->title,sizeof o->title,v[3]) &&
       utf8_copy(o->sub,sizeof o->sub,v[4]);
  }
  sqlite3_finalize(s);
  return ok;
}

static void mail_revoke(RFStore *db,const RFMailQuery *q);

static int mail_denied(long status)
{
  return status==401 || status==403 || status==404;
}

// @relation(RF-SW-MESS-DOC-002, scope=line, role=Implementation)
static int mail_bodies(RFStore *db,const RFNoc *noc,const cJSON *doc,const char *refs,long *status)
{
  const cJSON *rows=get(doc,"bodies"),*row;
  MailOwner owners[4];
  int count=0;
  if (!cJSON_IsArray(rows) || !rows->child) return 0;
  cJSON_ArrayForEach(row,rows) {
    const char *ref=str(row,"ref");
    if (!key_ok(ref) || strncmp(refs,ref,64) || count>=4) return 0;
    refs+=64;
    if (*refs==',') ++refs;
    MailOwner *o=&owners[count++];
    if (!mail_owner(db,ref,o)) return 0;
    char *path=mail_content(o->q.account,o->q.folder,o->q.key);
    int ok=path && wire_fields(row,2) && assemble(noc,cJSON_GetObjectItemCaseSensitive(row,"document"),DOC_MAIL,path,NULL,status);
    sqlite3_free(path);
    if (!ok) {
      if (mail_denied(*status)) mail_revoke(db,&o->q);
      return 0;
    }
  }
  if (*refs || rf_store_begin(db)!=SQLITE_OK) return 0;
  count=0;
  int ok=1;
  cJSON_ArrayForEach(row,rows) {
    MailOwner *o=&owners[count++];
    ok=ok && mail_publish(db,&o->q,str(row,"ref"),get(row,"document"),o->title,o->sub);
  }
  return finish(db,ok && mail_trim(db));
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

static void mail_revoke(RFStore *db,const RFMailQuery *q)
{
  if (rf_store_begin(db)==SQLITE_OK)
    (void)finish(db,mail_sql(db,"DELETE FROM documents WHERE module=4 AND owner=%Q AND box=%Q AND id=%Q;"
      "DELETE FROM mail_bodies WHERE ref IN (SELECT ref FROM mail_items JOIN mail_pages ON page=k "
      "WHERE a=%Q AND f=%Q AND id=%Q)",q->account,q->folder,q->key,q->account,q->folder,q->key));
}

/* Missing metadata (old cache, pending provider) is not an empty manifest. */
void rf_mail_parts(RFStore *db,const RFMailQuery *q,RFMailDocument *d)
{
  char *query=sqlite3_mprintf("SELECT p.parts FROM mail_parts p JOIN documents d ON d.module=4 AND d.slot=-1 "
    "AND d.owner=p.a AND d.box=p.f AND d.id=p.id AND d.ref=p.ref WHERE p.a=%Q AND p.f=%Q AND p.id=%Q",
    q->account,q->folder,q->key);
  char *json=query ? mail_scalar(db,query) : NULL;
  sqlite3_free(query);
  cJSON *parts=json ? cJSON_Parse(json) : NULL;
  sqlite3_free(json);
  int n=cJSON_GetArraySize(parts);
  if (cJSON_IsArray(parts) && n<=4096 && (!n || (d->parts=calloc((size_t)n,sizeof *d->parts)))) {
    const cJSON *part;
    cJSON_ArrayForEach(part,parts) {
      RFMailPart *p=&d->parts[d->part_count];
      const char *id=str_or(part,"id"), *name=str_or(part,"name");
      if (!*id || strlen(id)>=sizeof p->id) continue;
      strcpy(p->id,id);
      utf8_copy(p->name,sizeof p->name,*name ? name : "Attachment");
      utf8_copy(p->mime,sizeof p->mime,str_or(part,"mime"));
      const cJSON *size=get(part,"size");
      p->size=cJSON_IsNumber(size) && size->valuedouble>=0 && size->valuedouble<=9007199254740991. ?
        (int64_t)size->valuedouble : -1;
      /* Cached manifests may carry the old 4 MiB tooLarge flag. */
      p->oversized=p->size>=0 ? p->size>RF_MAIL_TRANSFER : cJSON_IsTrue(get(part,"tooLarge"));
      d->part_count++;
    }
    d->parts_known=d->part_count==n;
  }
  cJSON_Delete(parts);
}

static int mail_exact(RFStore *db,const RFMailQuery *q,const cJSON *row)
{
  char *query=sqlite3_mprintf("SELECT ref FROM mail_items JOIN mail_pages ON page=k "
    "WHERE a=%Q AND f=%Q AND id=%Q ORDER BY old LIMIT 1",q->account,q->folder,q->key);
  char *ref=query ? mail_scalar(db,query) : NULL;
  char sub[RF_TITLE_SIZE];
  mail_subtitle(sub,row);
  int ok=query && mail_publish(db,q,ref?ref:"",get(row,"document"),str_or(row,"subject"),sub);
  const cJSON *parts=get(row,"attachments");
  if (ok && cJSON_IsArray(parts)) {
    char *json=cJSON_PrintUnformatted(parts);
    ok=json && mail_sql(db,"INSERT OR REPLACE INTO mail_parts VALUES(%Q,%Q,%Q,%Q,%Q)",
                        q->account,q->folder,q->key,ref?ref:"",json);
    cJSON_free(json);
  }
  sqlite3_free(ref);
  sqlite3_free(query);
  return ok;
}

static int thread_member(RFMailQuery *target,const cJSON *row)
{
  const char *box=str_or(row,"mailbox"),*id=str_or(row,"id");
  return *box && *id && strlen(box)<sizeof target->folder && strlen(id)<sizeof target->key &&
    utf8_copy(target->folder,sizeof target->folder,box) && utf8_copy(target->key,sizeof target->key,id);
}

// @relation(RF-SW-MAIL-DOC-001, scope=line, role=Implementation)
static int mail_read(const RFNoc *noc,RFStore *db,const char *path,const RFMailQuery *exact,const char *account,const char *root)
{
  if (!path || !mail_schema(db)) return 0;
  for (int attempt=0;attempt<2;++attempt) {
    long status=0;
    cJSON *doc=json_status(noc,path,NULL,&status);
    const cJSON *rows=get(doc,"messages");
    const cJSON *first=exact ? doc : rows ? rows->child : NULL;
    int ok=doc && !number(doc,"errorCount") && !cJSON_IsTrue(get(doc,"stale")) &&
      (exact ? !strcmp(str_or(doc,"id"),exact->key) : cJSON_IsArray(rows) && cJSON_GetArraySize(rows)<=100);
    RFMailQuery target={.kind=MAIL_READ};
    if (exact) target=*exact;
    else utf8_copy(target.account,sizeof target.account,account);
    if (mail_denied(status)) {
      if (exact) mail_revoke(db,exact);
      else mail_sql(db,"DELETE FROM mail_thread_members WHERE a=%Q AND root=%Q",account,root);
    }
    size_t left=32u*1024u*1024u;
    for (const cJSON *row=first;ok && row;row=row->next) {
      cJSON *value=cJSON_GetObjectItemCaseSensitive(row,"document");
      if (!exact && !thread_member(&target,row)) {
        ok=wire_state(value)==RF_DOC_UNAVAILABLE && wire_fields(value,2);
        continue;
      }
      char *content=mail_content(target.account,target.folder,target.key);
      ok=content && !get(row,"html") && !get(row,"text") &&
        assemble(noc,value,DOC_MAIL,content,NULL,&status) && (size_t)number(value,"bytes")<=left;
      sqlite3_free(content);
      if (ok) left-=(size_t)number(value,"bytes");
      else if (mail_denied(status)) mail_revoke(db,&target);
    }
    if (ok && rf_store_begin(db)==SQLITE_OK) {
      int pos=0;
      if (!exact) ok=mail_sql(db,"DELETE FROM mail_thread_members WHERE a=%Q AND root=%Q",account,root);
      for (const cJSON *row=first;ok && row;row=row->next) {
        int placed=exact || thread_member(&target,row);
        if (placed) ok=mail_exact(db,&target,row);
        if (ok && !exact) ok=mail_sql(db,"INSERT INTO mail_thread_members VALUES(%Q,%Q,%d,%Q,%Q)",
          account,root,++pos,placed ? target.folder : "",placed ? target.key : "");
      }
      ok=finish(db,ok && mail_trim(db));
    } else ok=0;
    cJSON_Delete(doc);
    if (status!=409) return ok;
  }
  return 0;
}

int rf_noc_mail_thread(const RFNoc *noc,RFStore *db,const char *account,const char *id)
{
  char a[3*RF_ID_SIZE],key[3*RF_ID_SIZE];
  if (!account || !*account || !id || !*id || strlen(account)>=RF_ID_SIZE || strlen(id)>=RF_ID_SIZE ||
      !encode(a,sizeof a,account) || !encode(key,sizeof key,id)) return 0;
  char *path=sqlite3_mprintf("/api/mess/mail/thread?account=%s&id=%s&format=doc-v1",a,key);
  int ok=mail_read(noc,db,path,NULL,account,id);
  sqlite3_free(path);
  return ok;
}

static int mail_fetch(RFStore *db,const RFNoc *noc,const char *page,const char *refs,const char *since)
{
  char *path=page ? sqlite3_mprintf(MAIL_API "?page=%s&format=doc-v1",page) :
    refs ? sqlite3_mprintf(MAIL_API "?bodies=%s&format=doc-v1",refs) :
    sqlite3_mprintf(MAIL_API "?format=doc-v1%s%s",since?"&since=":"",since?since:"");
  int result=-1;
  if (refs && path) {
    for (int i=0;i<2;++i) {
      long status=0;
      cJSON *doc=json_status(noc,path,NULL,&status);
      /* A denied envelope covers every requested owner. Continuation
       * denials inside mail_bodies are scoped to just that member. */
      if (!doc && mail_denied(status)) {
        for (const char *p=refs;*p;) {
          char ref[65];
          MailOwner owner;
          sqlite3_snprintf(sizeof ref,ref,"%.64s",p);
          if (key_ok(ref) && mail_owner(db,ref,&owner)) mail_revoke(db,&owner.q);
          p+=strcspn(p,",");
          if (*p) ++p;
        }
      }
      if (doc && mail_bodies(db,noc,doc,refs,&status)) result=1;
      cJSON_Delete(doc);
      if (status!=409) break;
    }
    sqlite3_free(path);
    return result;
  }
  cJSON *doc=path ? json_get(noc,path) : NULL;
  sqlite3_free(path);
  if (doc && rf_store_begin(db)==SQLITE_OK) {
    int same=since && cJSON_IsTrue(get(doc,"unchanged"));
    int ok=page ? mail_page(db,doc,page) : same || mail_manifest(db,doc);
    const cJSON *ref,*again=get(doc,"revalidate");
    /* MESS rotates unhinted refs even when the manifest is unchanged. */
    if (again && (!cJSON_IsArray(again) || cJSON_GetArraySize(again)>8)) ok=0;
    cJSON_ArrayForEach(ref,again) {
      const char *key=cJSON_GetStringValue(ref);
      ok=ok && key_ok(key) && mail_sql(db,"UPDATE mail_items SET retry=-1 WHERE ref=%Q AND retry=0",key);
    }
    if (finish(db,ok)) result=same ? 0 : 2;
  }
  cJSON_Delete(doc);
  return result;
}

int rf_mail_step(const RFNoc *noc,RFStore *db,int manifest)
{
  if (manifest && !mail_schema(db)) return -1;
  char *since=manifest ? mail_scalar(db,"SELECT revision FROM mail_catalog_state") : NULL;
  char *page=manifest ? NULL : mail_scalar(db,"SELECT k FROM mail_pages JOIN mail_catalog USING(a,f) "
    "WHERE old=0 AND ready=0 AND archive=0 ORDER BY pos,role='inbox' DESC,mail_pages.rowid LIMIT 1");
  char *refs=manifest || page ? NULL : mail_scalar(db,"SELECT group_concat(ref) FROM (SELECT DISTINCT i.ref FROM mail_items i "
    "JOIN mail_pages p ON p.k=i.page LEFT JOIN documents d ON d.module=4 AND d.owner=p.a AND d.box=p.f AND d.id=i.id "
    "AND d.ref=i.ref AND d.profile='rf-md-1' WHERE (d.ref IS NULL OR i.retry!=0) AND i.hydrate=1 "
    "AND p.old=0 AND i.retry<=CAST(strftime('%s','now') AS INTEGER) ORDER BY i.retry DESC,i.rowid LIMIT 4)");
  int result=manifest || page || refs ? mail_fetch(db,noc,page,refs,since) : 0;
  sqlite3_free(page); sqlite3_free(refs); sqlite3_free(since);
  return result;
}

/* The server counted the whole mirror. Only adjust live acknowledgments
 * on that exact catalog's pages, never the previous generation or a partial
 * count of downloaded envelopes. Unknown totals stay NULL. */
#define MAIL_TOTALS \
  "WITH delta AS (SELECT p.a,p.f,sum((ack.state=0)-(substr(i.subtitle,1,8)='Unread  ')) AS change " \
  "FROM mail_ack ack CROSS JOIN mail_pages p ON p.k=ack.page CROSS JOIN mail_items i " \
  "ON i.page=ack.page AND i.id=ack.id WHERE p.old=0 AND ack.until>strftime('%%s','now') GROUP BY p.a,p.f) "
#define MAIL_COUNT "n.unread+coalesce(d.change,0)"
#define MAIL_COUNTS_JOIN " LEFT JOIN mail_counts n USING(a,f) LEFT JOIN delta d USING(a,f) "

/* No network, schema writes or JSON decoding on the UI thread. */
sqlite3_stmt *rf_mail_cached(RFStore *db,const RFMailQuery *q)
{
  char *query=NULL;
  sqlite3_stmt *s=NULL;
  if (q->kind==MAIL_ACCOUNTS) query=sqlite3_mprintf("SELECT a,title,role FROM mail_catalog WHERE f='' ORDER BY rowid");
  if (q->kind==MESS_MENU) query=sqlite3_mprintf(MAIL_TOTALS
    ", roles AS (SELECT a,max(CASE WHEN role='inbox' THEN f END) AS f,"
    "sum(role='archive')=1 AS archive,sum(role='trash')=1 AS trash FROM mail_catalog "
    "WHERE f!='' GROUP BY a HAVING sum(role='inbox')=1) "
    "SELECT r.a,r.f," MAIL_COUNT ",r.archive,r.trash,account.role='local',account.title FROM roles r" MAIL_COUNTS_JOIN
    "JOIN mail_catalog account ON account.a=r.a AND account.f='' ORDER BY account.rowid");
  if (q->kind==MAIL_FOLDERS) query=sqlite3_mprintf(MAIL_TOTALS
    "SELECT m.f,m.title,m.role," MAIL_COUNT " FROM mail_catalog m" MAIL_COUNTS_JOIN
    "WHERE m.a=%Q AND m.f!='' ORDER BY m.role='inbox' DESC,m.rowid",q->account);
  /* Subject, reading body, literal envelope, and explicit state. */
  /* Select a single member without materializing every body. A missing
   * placement keeps its position but cannot resolve another box's body. */
  if (q->kind==MAIL_READ && q->thread) query=sqlite3_mprintf(
    "SELECT d.title,d.markdown,trim(t.f||'  '||coalesce(d.subtitle,'')),coalesce(d.state,%d),"
    "(SELECT count(*) FROM mail_thread_members WHERE a=t.a AND root=t.root),t.f,t.id "
    "FROM mail_thread_members t LEFT JOIN documents d ON d.module=4 AND d.owner=t.a "
    "AND d.box=t.f AND d.id=t.id AND d.slot=-1 AND d.profile='rf-md-1' "
    "AND d.ref=coalesce((SELECT i.ref FROM mail_pages p JOIN mail_items i ON i.page=p.k "
    "WHERE p.a=t.a AND p.f=t.f AND i.id=t.id ORDER BY p.old LIMIT 1),'') "
    "WHERE t.a=%Q AND t.root=%Q AND t.pos=%d",RF_DOC_UNAVAILABLE,q->account,q->key,q->thread);
  else if (q->kind==MAIL_READ) query=sqlite3_mprintf(
    "WITH current AS (SELECT i.title,i.subtitle,i.ref FROM mail_pages p JOIN mail_items i ON i.page=p.k "
    "WHERE p.a=%Q AND p.f=%Q AND i.id=%Q ORDER BY p.old LIMIT 1) "
    "SELECT d.title,d.markdown,d.subtitle,d.state FROM documents d WHERE module=4 AND owner=%Q AND box=%Q "
    "AND id=%Q AND slot=-1 AND profile='rf-md-1' AND (ref=(SELECT ref FROM current) OR (ref='' AND NOT EXISTS(SELECT 1 FROM current))) "
    "UNION ALL SELECT i.title,coalesce(b.body,''),i.subtitle,CASE WHEN b.body IS NULL OR (b.body='' AND b.html!='') "
    "THEN %d ELSE 0 END FROM current i JOIN mail_bodies b USING(ref) LIMIT 1",
    q->account,q->folder,q->key,q->account,q->folder,q->key,RF_DOC_RECONNECT);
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
      "AND (p.k IS NULL OR (p.archive=1 AND p.ready=0)) AND NOT EXISTS(SELECT 1 FROM cur) "
      "AND EXISTS(SELECT 1 FROM mail_catalog a WHERE a.a=m.a AND a.f='' AND a.role='local') ORDER BY n",
      q->account,q->folder,q->key,q->key,q->account,q->folder,q->key);
  }
  if (query) sqlite3_prepare_v2(db->db,query,-1,&s,NULL);
  sqlite3_free(query);
  return s;
}
