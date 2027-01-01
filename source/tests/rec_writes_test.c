/* Exercise actual REC outbox and final snapshot commits on an isolated WAL.
 * The 50k case is opt-in for profiling, not a wall-clock assertion in CI. */
#include "noc_outbox.h"
#include <assert.h>
#include <cJSON.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EPOCH "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:"
#define NEXT "aaaaaaaa-bbbb-cccc-dddd-111111111111:"
#define SCOPE "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
#define FINAL "{\"snapshot\":true,\"reset\":false,\"more\":false,\"cursor\":\"" NEXT "3\",\"rows\":[]}"
static const char *reply, *ack_cursor=EPOCH "2";
static int reject,detail,key_churn;

int rf_noc_request(const RFNoc *noc,const char *path,const char *body,RFResponse *r)
{
  (void)noc;
  assert(!body && strstr(path,"/api/rec/sync?") && reply);
  *r=(RFResponse){200,strdup(reply),strlen(reply)};
  return 1;
}

int rf_noc_request_kind(const RFNoc *noc,const char *path,const char *kind,const char *body,RFResponse *r)
{
  (void)noc;
  assert(!strcmp(path,"/api/rec/read") && !strcmp(kind,"rec-read"));
  cJSON *doc=cJSON_Parse(body);
  const char *op=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(doc,"operationId"));
  assert(op && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(doc,"scope")),SCOPE));
  char *data=sqlite3_mprintf("{\"operationId\":\"%s\",\"id\":\"%s\",\"accepted\":true,\"read\":true,\"cursor\":\"%s\"}",
    op,SCOPE,ack_cursor);
  assert(data);
  *r=(RFResponse){reject?409:200,strdup(data),strlen(data)};
  sqlite3_free(data); cJSON_Delete(doc);
  return 1;
}

void rf_noc_response_free(RFResponse *r) { free(r->data); }

static void exec(RFStore *db,const char *query)
{
  char *error=NULL;
  int rc=sqlite3_exec(db->db,query,NULL,NULL,&error);
  if (rc!=SQLITE_OK) fprintf(stderr,"%s: %.160s\n",error?error:"SQL error",query);
  sqlite3_free(error);
  assert(rc==SQLITE_OK);
}

static int scalar(RFStore *db,const char *query)
{
  sqlite3_stmt *s=NULL;
  assert(sqlite3_prepare_v2(db->db,query,-1,&s,NULL)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW);
  int value=sqlite3_column_int(s,0);
  sqlite3_finalize(s);
  return value;
}

#define ID "printf('%08x%056x',i*2654435761&4294967295,i)"
#define SOURCE(i) "printf('%064x',1+(" i ")%32)"
#define MEMBERS "WITH RECURSIVE ids(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM ids WHERE i<31) "
static void seed(RFStore *db,int rows)
{
  assert(rf_store_begin(db)==SQLITE_OK);
  exec(db,MEMBERS "INSERT INTO rec_sources SELECT 0," SOURCE("i") ",'Feed',i%8!=0 OR i=0,0,0 FROM ids WHERE i%2=0;"
    MEMBERS "INSERT INTO rec_shows SELECT 0," SOURCE("i") ",'Show',i%8!=1,1 FROM ids WHERE i%2=1 OR i=0;"
    "INSERT INTO rec_folders SELECT 0,id,'" SCOPE "','News','' FROM rec_sources;"
    "INSERT INTO rec_show_folders SELECT 0,id,'" SCOPE "','Podcasts','' FROM rec_shows;"
    "INSERT INTO rec_state VALUES(0,'ready',NULL);UPDATE rec_pod_schema SET ready=1;");
  char *sql=sqlite3_mprintf("CREATE TEMP TABLE seed(i INTEGER PRIMARY KEY);"
    "INSERT INTO seed WITH RECURSIVE ids(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM ids WHERE i+1<%d) SELECT i FROM ids;",rows);
  assert(sql); exec(db,sql); sqlite3_free(sql);
  exec(db,"INSERT INTO rec_items SELECT 0," ID "," SOURCE("i") ",CASE WHEN i=28 THEN NULL ELSE 1700000000+i/64 END,'Article or episode',"
    "'Author','https://fixture.invalid/','A synthetic summary','full',printf('%064x',i),i%7=0 FROM seed;"
    "INSERT INTO rec_descriptors SELECT 0,id,ref,2,'' FROM rec_items;"
    "INSERT INTO rec_podcasts SELECT 0," ID ",printf('%064x',i),'audio/mpeg',1050,900000,'',0,0,0,0,1,"
    "CASE WHEN i%5=1 THEN 210000 ELSE 0 END,CASE WHEN i%5<2 THEN 1700000000+i ELSE 0 END,0,0 "
    "FROM seed WHERE i%2=1 OR i%32=0;DROP TABLE seed;");
  assert(rf_store_cursor_set(db,RF_REC,EPOCH "1")==SQLITE_OK && rf_store_commit(db)==SQLITE_OK);
}

static void check_projection(RFStore *db,int indexed)
{
  if (!indexed) return;
  exec(db,"CREATE TEMP VIEW expected_keys AS SELECT i.id,i.source,i.stamp,coalesce("
    "(SELECT desired FROM rec_pending WHERE id=i.id ORDER BY rowid DESC LIMIT 1),i.read,0) AS seen,"
    "CASE WHEN p.duration>480000 AND p.position>p.duration/10 AND p.position<p.duration-p.duration/10 THEN 1 ELSE 0 END AS progress,"
    "max(coalesce(p.listened,0),coalesce(p.completed,0)) AS history FROM rec_items i "
    "LEFT JOIN rec_podcasts p ON p.stage=0 AND p.id=i.id WHERE i.stage=0;"
    "CREATE TEMP VIEW expected_totals AS SELECT source,seen,progress,history>0,count(*) FROM expected_keys GROUP BY 1,2,3,4;");
  assert(!scalar(db,"SELECT EXISTS(SELECT * FROM expected_keys EXCEPT SELECT id,source,stamp,seen,progress,history FROM rec_list_keys)"
    " OR EXISTS(SELECT id,source,stamp,seen,progress,history FROM rec_list_keys EXCEPT SELECT * FROM expected_keys)"
    " OR EXISTS(SELECT * FROM expected_totals EXCEPT SELECT * FROM rec_list_totals)"
    " OR EXISTS(SELECT * FROM rec_list_totals EXCEPT SELECT * FROM expected_totals)"));
  exec(db,"CREATE TEMP VIEW expected_heads AS SELECT source,-stamp,id FROM (SELECT source,stamp,id,"
    "row_number() OVER (PARTITION BY source ORDER BY -stamp,id) AS n FROM expected_keys) WHERE n=1");
  assert(!scalar(db,"SELECT EXISTS(SELECT * FROM expected_heads EXCEPT SELECT * FROM rec_list_heads)"
    " OR EXISTS(SELECT * FROM rec_list_heads EXCEPT SELECT * FROM expected_heads)"));
  exec(db,"DROP VIEW expected_heads;DROP VIEW expected_totals;DROP VIEW expected_keys;");
}

static void item_id(char id[65],unsigned i)
{
  snprintf(id,65,"%08x%056x",i*2654435761u,i);
}

static double ms(void)
{
  struct timespec t;
  assert(!clock_gettime(CLOCK_MONOTONIC,&t));
  return t.tv_sec*1000.0+t.tv_nsec/1000000.0;
}

typedef struct {
  RFStore db;
  pthread_mutex_t mutex;
  pthread_cond_t cond;
  int go,attempt,indexed,seen,mark,begins,wait_for_begin;
  double mark_ms,read_ms,lock_start,lock_ms,wait_ms;
  long long steps;
} Probe;

/* Start the real foreground write only after the other connection acquired the
 * WAL writer lock, retaining the production 500 ms busy timeout. A read must
 * see the previous commit while the writer is in the transaction. */
static int attempting(unsigned type,void *ctx,void *s,void *x)
{
  Probe *p=ctx;
  if (!strcmp(sqlite3_sql(s),"BEGIN IMMEDIATE")) {
    if (type==SQLITE_TRACE_PROFILE) p->wait_ms=*(sqlite3_int64 *)x/1000000.0;
    else {
      pthread_mutex_lock(&p->mutex);
      p->attempt=1;
      pthread_cond_signal(&p->cond);
      pthread_mutex_unlock(&p->mutex);
    }
  }
  return 0;
}

static void *compete(void *ctx)
{
  Probe *p=ctx;
  pthread_mutex_lock(&p->mutex);
  while (!p->go) pthread_cond_wait(&p->cond,&p->mutex);
  pthread_mutex_unlock(&p->mutex);
  double start=ms();
  assert(scalar(&p->db,p->indexed ? "SELECT sum(n) FROM rec_list_totals WHERE seen=1" :
    "SELECT count(*) FROM rec_visible WHERE seen=1")==p->seen);
  p->read_ms=ms()-start;
  assert(!sqlite3_trace_v2(p->db.db,SQLITE_TRACE_STMT|SQLITE_TRACE_PROFILE,attempting,p));
  char id[65];
  /* id for i=8: outside the bulk scope, present throughout replacement. */
  item_id(id,8);
  start=ms(); p->mark=rf_rec_queue(&p->db,id,1,NULL); p->mark_ms=ms()-start;
  return NULL;
}

static int trace(unsigned type,void *ctx,void *s,void *x)
{
  Probe *p=ctx;
  if (type==SQLITE_TRACE_PROFILE) {
    int steps=sqlite3_stmt_status(s,SQLITE_STMTSTATUS_VM_STEP,1);
    p->steps+=steps;
    if (!strcmp(sqlite3_sql(s),"BEGIN IMMEDIATE")) p->lock_start=ms();
    if (!strcmp(sqlite3_sql(s),"COMMIT") && p->go) p->lock_ms=ms()-p->lock_start;
    double elapsed=*(sqlite3_int64 *)x/1000000.0;
    if (detail && elapsed>=1) printf("    %7.1f ms %8d steps %.128s\n",elapsed,steps,sqlite3_sql(s));
  } else if (!strcmp(sqlite3_sql(s),"BEGIN IMMEDIATE")) {
    ++p->begins;
  } else if (!p->go && p->begins==p->wait_for_begin && !sqlite3_get_autocommit(sqlite3_db_handle(s)) && strncmp(x,"--",2)) {
    pthread_mutex_lock(&p->mutex);
    p->go=1;
    pthread_cond_signal(&p->cond);
    while (!p->attempt) pthread_cond_wait(&p->cond,&p->mutex);
    pthread_mutex_unlock(&p->mutex);
  }
  return 0;
}

static void profile(RFStore *db,const char *file,int indexed,int action,long long budget,int enforce)
{
  static const char *const name[]={"mark","reject","publish"};
  Probe p={.mutex=PTHREAD_MUTEX_INITIALIZER,.cond=PTHREAD_COND_INITIALIZER,.indexed=indexed,.wait_for_begin=action==1?2:1};
  assert(rf_store_open(&p.db,file)==SQLITE_OK);
  exec(&p.db,"PRAGMA synchronous=FULL;PRAGMA wal_autocheckpoint=0;");
  exec(db,"PRAGMA wal_checkpoint(TRUNCATE);");
  p.seen=scalar(db,indexed?"SELECT sum(n) FROM rec_list_totals WHERE seen=1":"SELECT count(*) FROM rec_visible WHERE seen=1");
  pthread_t thread;
  assert(!pthread_create(&thread,NULL,compete,&p));
  assert(!sqlite3_trace_v2(db->db,SQLITE_TRACE_STMT|SQLITE_TRACE_PROFILE,trace,&p));
  RFNoc noc={0};
  double start=ms();
  assert(action==0 ? rf_rec_queue(db,SCOPE,1,EPOCH "1") : action==1 ? rf_noc_dispatch(&noc,db) : rf_rec_step(&noc,db,1,"")==1);
  double elapsed=ms()-start;
  assert(!sqlite3_trace_v2(db->db,0,NULL,NULL));
  assert(p.go && p.attempt); /* Never join a probe that the write didn't start. */
  assert(!pthread_join(thread,NULL));
  pthread_cond_destroy(&p.cond); pthread_mutex_destroy(&p.mutex);
  rf_store_close(&p.db);
  long long wal=(long long)scalar(db,"PRAGMA page_size")+24;
  /* Page counts are measured after joining both writers, including the single mark. */
  char wal_path[256]; snprintf(wal_path,sizeof wal_path,"%s-wal",file);
  FILE *f=fopen(wal_path,"rb"); assert(f && !fseek(f,0,SEEK_END));
  long wal_bytes=ftell(f); fclose(f);
  printf("%s %.1f ms (lock %.1f ms), %lld steps, reader %.2f ms, competing mark %s %.1f ms (wait %.1f ms), "
    "WAL %ld bytes (%lld frames)\n",name[action],elapsed,p.lock_ms,p.steps,p.read_ms,p.mark?"ok":"busy",p.mark_ms,p.wait_ms,
    wal_bytes,(wal_bytes-32)/wal);
  fflush(stdout);
  assert(!enforce || (p.steps>0 && p.steps<budget));
}

static void replacement(RFStore *db)
{
  /* The wire pages normally fill these same staging tables. Use SQL to seed
   * the large backlog, exercising the real final page, receipt and cursor. */
  RFNoc noc={0};
  reply="{\"snapshot\":true,\"reset\":true,\"more\":true,\"cursor\":\"" NEXT "3:1\",\"rows\":["
    "{\"type\":\"config\",\"status\":\"ready\"}]}";
  assert(rf_rec_step(&noc,db,1,"")==2);
  exec(db,"BEGIN IMMEDIATE;"
    "INSERT INTO rec_items SELECT 1,id,source,stamp,title||' (refetched)',author,url,summary,kind,ref,read FROM rec_items WHERE stage=0;"
    "INSERT INTO rec_sources SELECT 1,id,title,active,failed,success FROM rec_sources WHERE stage=0;"
    "INSERT INTO rec_shows SELECT 1,id,title,active,known FROM rec_shows WHERE stage=0;"
    "INSERT INTO rec_folders SELECT 1,source,id,title,parent FROM rec_folders WHERE stage=0;"
    "INSERT INTO rec_show_folders SELECT 1,source,id,title,parent FROM rec_show_folders WHERE stage=0;"
    "INSERT INTO rec_podcasts SELECT 1,id,ref,mime,bytes,duration,artwork,season,episode,read_at,expires,eligible,position,listened,completed,ordinal FROM rec_podcasts WHERE stage=0;"
    "INSERT INTO rec_descriptors SELECT 1,id,ref,state,revision FROM rec_descriptors WHERE stage=0;"
    "DELETE FROM rec_descriptors WHERE stage=1 AND id=(SELECT min(id) FROM rec_items WHERE stage=1);"
    "DELETE FROM rec_podcasts WHERE stage=1 AND id=(SELECT min(id) FROM rec_items WHERE stage=1);"
    "DELETE FROM rec_items WHERE stage=1 AND id=(SELECT min(id) FROM rec_items WHERE stage=1);"
    "INSERT INTO rec_items VALUES(1,'" SCOPE "',printf('%064x',1),NULL,'New','','','','full','" SCOPE "',0);"
    "INSERT INTO rec_descriptors VALUES(1,'" SCOPE "','" SCOPE "',2,'');"
    "UPDATE rec_items SET read=1-read,stamp=stamp+10,source=printf('%064x',3) WHERE stage=1 AND substr(id,1,2)='09';"
    "UPDATE rec_podcasts SET position=300000,listened=1234 WHERE stage=1 AND substr(id,1,2)='0a';");
  if (key_churn) exec(db,"UPDATE rec_items SET stamp=stamp+1000 WHERE stage=1;");
  assert(rf_store_commit(db)==SQLITE_OK);
  reply=FINAL;
}

static void clear_fixture_singles(RFStore *db)
{
  /* These deliberately local operations have no network replies in this fixture. */
  exec(db,"DELETE FROM rec_pending WHERE op IN (SELECT operation FROM outbox WHERE thread!='" SCOPE "');"
    "DELETE FROM noc_intents WHERE operation IN (SELECT operation FROM outbox WHERE thread!='" SCOPE "');"
    "DELETE FROM outbox WHERE thread!='" SCOPE "';");
}

static int version(RFStore *db,const char *kind)
{
  char *query=sqlite3_mprintf("SELECT version FROM rec_snapshot_versions WHERE kind=%Q",kind);
  assert(query);
  int value=scalar(db,query);
  sqlite3_free(query);
  return value;
}

static void check_seen_versions(void)
{
  RFStore db={0};
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_noc_outbox_init(&db));
  exec(&db,"INSERT INTO rec_sources VALUES(0,'shared','Shared',1,0,0),(0,'news','News',1,0,0);"
    "INSERT INTO rec_shows VALUES(0,'shared','Shared',1,1);"
    "WITH RECURSIVE ids(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM ids WHERE i<63) "
    "INSERT INTO rec_items(stage,id,source,read) SELECT 0,printf('%064x',i),'shared',i%2 FROM ids;"
    "INSERT INTO rec_pending SELECT id,'swap',CASE id WHEN printf('%064x',0) THEN 1 WHEN printf('%064x',1) THEN 0 ELSE read END,NULL "
    "FROM rec_items ORDER BY id;"
    "INSERT INTO rec_items(stage,id,source,read) VALUES(0,'" SCOPE "','news',0);");
  int news=version(&db,"news"),pod=version(&db,"podcast"),active=version(&db,"podcast_active");
  assert(news==2 && pod==2 && active==2);
  assert(scalar(&db,"SELECT n FROM rec_list_totals WHERE source='shared' AND seen=1")==32);
  assert(rf_store_begin(&db)==SQLITE_OK && rf_rec_reject_read(&db,"swap") && rf_store_commit(&db)==SQLITE_OK);
  /* Equal and opposite moves leave the buckets alone but swap membership. */
  assert(scalar(&db,"SELECT n FROM rec_list_totals WHERE source='shared' AND seen=1")==32);
  assert(scalar(&db,"SELECT seen FROM rec_list_keys WHERE id=printf('%064x',0)")==0);
  assert(scalar(&db,"SELECT seen FROM rec_list_keys WHERE id=printf('%064x',1)")==1);
  assert(version(&db,"news")==news+1 && version(&db,"podcast")==pod+1 && version(&db,"podcast_active")==active+1);
  check_projection(&db,1);

  assert(rf_rec_queue(&db,SCOPE,1,NULL));
  assert(version(&db,"news")==news+2 && version(&db,"podcast")==pod+1 && version(&db,"podcast_active")==active+1);
  assert(rf_rec_queue(&db,SCOPE,1,NULL)); /* No effective change. */
  assert(version(&db,"news")==news+2);
  exec(&db,"UPDATE rec_pending SET until='" EPOCH "2';");
  assert(version(&db,"news")==news+2);

  assert(rf_store_cursor_set(&db,RF_REC,EPOCH "1")==SQLITE_OK);
  int published=version(&db,"published");
  assert(rf_store_cursor_set(&db,RF_REC,EPOCH "1")==SQLITE_OK);
  assert(version(&db,"published")==published+1);
  rf_store_close(&db);
}

int main(int argc,char **argv)
{
  int rows=6144,indexed=1,enforce=1;
  for (int i=1;i<argc;++i) {
    if (!strcmp(argv[i],"--profile")) enforce=0;
    else if (!strcmp(argv[i],"--detail")) detail=1,enforce=0;
    else if (!strcmp(argv[i],"--key-churn")) key_churn=1,enforce=0;
    else if (!strcmp(argv[i],"--unindexed")) indexed=enforce=0;
    else rows=atoi(argv[i]);
  }
  assert(rows>=6144);
  if (enforce) check_seen_versions();
  char file[]=".rec-writes-test-XXXXXX";
  int fd=mkstemp(file); assert(fd>=0 && !close(fd));
  RFStore db; RFNoc noc={0}; char cursor[RF_CURSOR_SIZE];
  assert(rf_store_open(&db,file)==SQLITE_OK && rf_noc_outbox_init(&db));
  exec(&db,"PRAGMA synchronous=FULL;PRAGMA wal_autocheckpoint=0;");
  assert(scalar(&db,"PRAGMA synchronous")==2);
  seed(&db,rows); check_projection(&db,indexed);
  int covered=scalar(&db,"SELECT count(*) FROM rec_items WHERE source IN "
    "(SELECT id FROM rec_sources WHERE active UNION SELECT id FROM rec_shows WHERE active)");
  int page_size=scalar(&db,"PRAGMA page_size");
  printf("%d rows: base storage %lld bytes\n",rows,(long long)scalar(&db,"PRAGMA page_count")*page_size);
  assert(!rf_rec_queue(&db,SCOPE,1,EPOCH "0"));
  int cache=scalar(&db,"PRAGMA cache_size");
  if (enforce) {
    exec(&db,"CREATE TEMP TRIGGER fail_mark BEFORE UPDATE OF seen ON rec_list_keys "
      "BEGIN SELECT raise(ABORT,'fixture');END;");
    assert(!rf_rec_queue(&db,SCOPE,1,EPOCH "1"));
    exec(&db,"DROP TRIGGER fail_mark;");
    assert(scalar(&db,"PRAGMA cache_size")==cache);
    assert(!scalar(&db,"SELECT count(*) FROM rec_pending"));
    assert(!scalar(&db,"SELECT count(*) FROM outbox"));
    check_projection(&db,indexed);
  }
  profile(&db,file,indexed,0,170LL*rows,enforce);
  assert(scalar(&db,"PRAGMA cache_size")==cache);
  assert(scalar(&db,"SELECT count(*) FROM rec_pending WHERE op=(SELECT operation FROM outbox WHERE thread='" SCOPE "')")==covered);
  check_projection(&db,indexed);
  char overlap[65]; item_id(overlap,14); /* Canonically read, inside the bulk scope. */
  if (enforce) assert(rf_rec_queue(&db,overlap,0,NULL));
  reject=1;
  profile(&db,file,indexed,1,235LL*rows,enforce);
  assert(scalar(&db,"PRAGMA cache_size")==cache);
  if (enforce) {
    char *query=sqlite3_mprintf("SELECT seen FROM rec_list_keys WHERE id=%Q",overlap);
    assert(query && scalar(&db,query)==0);
    sqlite3_free(query);
  }
  check_projection(&db,indexed);
  reject=0;
  clear_fixture_singles(&db);
  const char *previous=EPOCH "1";
  if (enforce) {
    assert(rf_rec_queue(&db,SCOPE,1,previous) && rf_noc_dispatch(&noc,&db));
    assert(scalar(&db,"SELECT count(*) FROM rec_pending WHERE until IS NOT NULL")==covered);
    /* A delta covering a bulk ACK uses the same set-based removal, but must
     * reveal canonical read (and keep any later intentions). */
    assert(rf_rec_queue(&db,overlap,0,NULL));
    reply="{\"snapshot\":false,\"reset\":false,\"more\":false,\"cursor\":\"" EPOCH "2\",\"rows\":[]}";
    assert(rf_rec_step(&noc,&db,1,"")==1);
    assert(scalar(&db,"SELECT count(*) FROM rec_pending")==1);
    assert(scalar(&db,"SELECT desired FROM rec_pending")==0);
    check_projection(&db,indexed);
    clear_fixture_singles(&db);
    previous=EPOCH "2";
    ack_cursor=EPOCH "3";
  }
  assert(rf_rec_queue(&db,SCOPE,1,previous) && rf_noc_dispatch(&noc,&db));
  assert(scalar(&db,"SELECT count(*) FROM rec_pending WHERE until IS NOT NULL")==covered);
  if (enforce) assert(rf_rec_queue(&db,overlap,0,NULL));
  replacement(&db); check_projection(&db,indexed);
  assert(rf_store_cursor_get(&db,RF_REC,cursor)==SQLITE_OK && !strcmp(cursor,previous));
  /* A failure late in publication must retain the old catalog, continuation,
   * revision and acknowledged-but-not-yet-covered overlay as one unit. */
  int published=enforce ? version(&db,"published") : 0;
  if (enforce) {
    exec(&db,"CREATE TEMP TRIGGER fail_publish BEFORE UPDATE ON rec_list_pending_version "
      "WHEN (SELECT cursor FROM cursors WHERE module=3)='" NEXT "3' BEGIN SELECT raise(ABORT,'fixture');END;");
    assert(rf_rec_step(&noc,&db,1,"")==-1);
    exec(&db,"DROP TRIGGER fail_publish;");
    assert(rf_store_cursor_get(&db,RF_REC,cursor)==SQLITE_OK && !strcmp(cursor,previous));
    assert(scalar(&db,"SELECT count(*) FROM rec_items WHERE stage=1")==rows);
    assert(scalar(&db,"SELECT next='" NEXT "3:1' FROM rec_state WHERE stage=1")==1);
    assert(version(&db,"published")==published);
    assert(scalar(&db,"SELECT count(*) FROM rec_pending WHERE until IS NOT NULL")==covered);
    check_projection(&db,indexed);
  }
  profile(&db,file,indexed,2,850LL*rows,enforce);
  int pages=scalar(&db,"PRAGMA page_count"),free_pages=scalar(&db,"PRAGMA freelist_count");
  printf("after publish: %lld bytes (%lld bytes not on freelist)\n",
    (long long)pages*page_size,(long long)(pages-free_pages)*page_size);
  assert(rf_store_cursor_get(&db,RF_REC,cursor)==SQLITE_OK && !strcmp(cursor,NEXT "3"));
  assert(!scalar(&db,"SELECT count(*) FROM rec_pending WHERE until IS NOT NULL"));
  if (enforce) {
    assert(version(&db,"published")==published+1);
    char *query=sqlite3_mprintf("SELECT (read=1 AND seen=0) FROM rec_visible WHERE id=%Q",overlap);
    assert(query && scalar(&db,query)==1);
    sqlite3_free(query);
  }
  assert(!scalar(&db,"SELECT count(*) FROM rec_items WHERE stage=1"));
  assert(scalar(&db,"SELECT count(*) FROM rec_items WHERE title='Article or episode (refetched)'")==rows-1);
  assert(scalar(&db,"SELECT count(*) FROM rec_items WHERE id='" SCOPE "' AND stamp IS NULL")==1);
  assert(!scalar(&db,"SELECT count(*) FROM rec_items WHERE substr(id,1,2)='09' AND source!=printf('%064x',3)"));
  assert(!scalar(&db,"SELECT count(*) FROM rec_podcasts WHERE substr(id,1,2)='0a' AND (position!=300000 OR listened!=1234)"));
  assert(scalar(&db,"SELECT count(*) FROM rec_descriptors WHERE id='" SCOPE "' AND ref=id AND state=2")==1);
  check_projection(&db,indexed);
  rf_store_close(&db);
  assert(rf_store_open(&db,file)==SQLITE_OK && rf_noc_outbox_init(&db));
  check_projection(&db,indexed);
  if (enforce) assert(!scalar(&db,"SELECT count(*) FROM pragma_integrity_check WHERE integrity_check!='ok'"));
  rf_store_close(&db); assert(!unlink(file));
  puts("rec-writes-test ok");
}
