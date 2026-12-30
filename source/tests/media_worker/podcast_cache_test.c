#include "media_worker.h"
#include "media_storage.h"
#include "media_wire.h"
#include "podcast_cache.h"
#include "bunk_auth.inc"
#include <SDL.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>

#define ID "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define REF "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define REV "6ed8919ce20490a5e3ad8630a4fab69475297abd07db73918dd5f36fcfaeb11b"
#define NS "podcast-cache-fixture"
static SDL_atomic_t wifi, online, second, gets, posts, releases, consent, audio_status, corrupt, big, large, catalog_calls;
static char live_session[129]; /* only the synchronous transport worker accesses it */
static SDL_atomic_t used_offset,late,blocked,invalid_resume;
static SDL_atomic_t free_mib;

int __wrap_gettimeofday(struct timeval *time,void *tz)
{
  assert(!tz);
  *time=(struct timeval){1700000000+SDL_AtomicGet(&second),0};
  return 0;
}
int __wrap_rf_podcast_wifi(void) { return SDL_AtomicGet(&wifi); }
int64_t __wrap_rf_podcast_available(RFMediaDisk *disk)
{
  assert(disk);
  return (int64_t)SDL_AtomicGet(&free_mib)*1024*1024;
}
int __wrap_rf_podcast_persist(int request)
{
  if (request) SDL_AtomicAdd(&consent,1);
  return SDL_AtomicGet(&consent) ? 0 : -1;
}
void rf_noc_profile_clear(RFNocProfile *p) { *p=(RFNocProfile){0}; }
void rf_noc_response_free(RFResponse *r) { free(r->data); *r=(RFResponse){0}; }
static int reply(RFResponse *r,long status,const char *body)
{
  r->status=status; r->length=strlen(body); r->data=strdup(body);
  assert(r->data);
  observe_status(status);
  return 1;
}
static int chunk(RFResponse *r,int offset,const char *ref,const char *version)
{
  assert(!strcmp(ref,REF));
  int many=SDL_AtomicGet(&big);
  const char *rev=many ? "cec91585589053708f72d48ab59d20da3bfc161fd0dc98ce9f45f6674f6b235b" : REV;
  assert(!strcmp(version,offset ? rev : ""));
  if (offset) SDL_AtomicSet(&used_offset,offset);
  if (many && offset==196608 && many==1) return 0;
  if (offset && SDL_AtomicCAS(&invalid_resume,1,2)) return reply(r,409,"{}");
  if (SDL_AtomicGet(&late)) {
    SDL_AtomicSet(&blocked,1);
    for (int i=0;i<500 && SDL_AtomicGet(&late);++i) SDL_Delay(10);
    assert(!SDL_AtomicGet(&late));
  }
  char *encoded=malloc(262145),*body=malloc(263168);
  assert(encoded && body);
  if ((many || SDL_AtomicGet(&large)) && !offset) { memset(encoded,'A',262144); encoded[262144]=0; }
  else strcpy(encoded,many ? "AAAA" : SDL_AtomicGet(&corrupt) ? "b3RoZXI=" : "YXVkaW8=");
  int total = SDL_AtomicGet(&large) ? 32*1024*1024+1 : many ? 196611 : 5;
  snprintf(body,263168,
    "{\"id\":\"%s\",\"ref\":\"%s\",\"offset\":%d,\"total\":%d,\"version\":\"%s\",\"mime\":\"audio/mpeg\",\"data\":\"%s\"}",
    ID,ref,offset,total,rev,encoded);
  int ok=reply(r,200,body);
  free(encoded); free(body);
  return ok;
}
int rf_noc_request(const RFNoc *n,const char *p,const char *j,RFResponse *r)
{
  (void)n; assert(!j);
  if (!strcmp(p,"/api/rec/storage")) return reply(r,200,"{\"news\":9,\"podcasts\":10,\"youtube\":12,\"audioBasis\":\"" ID "\",\"videoBasis\":\"" REF "\"}");
  assert(!strcmp(p,"/api/rec/catalog")); /* podcast does not need YouTube */
  SDL_AtomicAdd(&catalog_calls,1);
  return reply(r,404,"{}");
}
int rf_noc_media_get(const RFNoc *n,const char *p,const char *range,const char *tag,unsigned char *body,
    size_t cap,RFNocMediaResponse *r,RFNocMediaCancelled stop,void *context)
{
  (void)n;
  assert(!range && !tag && cap<=263168); /* never request a YouTube range */
  char ref[65],version[65]={0};
  int offset=-1,len=0;
  int fields=sscanf(p,"/api/rec/audio?id=" ID "&ref=%64[0-9a-f]&offset=%d&length=%d&version=%64[0-9a-f]",
    ref,&offset,&len,version);
  assert(offset>=0 && fields==(offset ? 4 : 3));
  assert(len>0 && len<=196608);
  SDL_AtomicAdd(&gets,1);
  RFResponse reply={0};
  int status=SDL_AtomicGet(&audio_status);
  int ok=SDL_AtomicGet(&online) && !stop(context) &&
    (status ? (reply.status=status,1) : chunk(&reply,offset,ref,version));
  if (ok && !stop(context)) {
    assert(reply.length<=cap);
    if (reply.length) memcpy(body,reply.data,reply.length);
    *r=(RFNocMediaResponse){.status=reply.status,.length=reply.length};
  } else ok=0;
  rf_noc_response_free(&reply);
  return ok;
}
int rf_noc_request_kind(const RFNoc *n,const char *p,const char *k,const char *j,RFResponse *r)
{
  (void)n;
  assert(!strcmp(p,"/api/rec/play") && !strcmp(k,"rec-play"));
  if (!SDL_AtomicGet(&online)) return 0;
  cJSON *root=cJSON_Parse(j);
  assert(root);
  const char *id=cJSON_GetObjectItemCaseSensitive(root,"id")->valuestring;
  const char *ref=cJSON_GetObjectItemCaseSensitive(root,"ref")->valuestring;
  const char *session=cJSON_GetObjectItemCaseSensitive(root,"session")->valuestring;
  assert(!strcmp(id,ID) && strlen(session)>=8 && strlen(session)<=128);
  int ok;
  if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root,"release"))) {
    assert(!strcmp(live_session,session));
    *live_session=0;
    SDL_AtomicAdd(&releases,1);
    char body[512];
    snprintf(body,sizeof body,"{\"id\":\"%s\",\"ref\":\"%s\",\"session\":\"%s\",\"released\":true}",id,ref,session);
    ok=reply(r,200,body);
  } else {
    assert(!*live_session || !strcmp(live_session,session));
    strcpy(live_session,session);
    SDL_AtomicAdd(&posts,1);
    int offset=cJSON_GetObjectItemCaseSensitive(root,"offset")->valueint;
    int len=cJSON_GetObjectItemCaseSensitive(root,"length")->valueint;
    assert(len>0 && len<=196608);
    ok=chunk(r,offset,ref,cJSON_GetObjectItemCaseSensitive(root,"version")->valuestring);
  }
  cJSON_Delete(root);
  return ok;
}
static int64_t scalar(RFStore *db,const char *query)
{
  sqlite3_stmt *s=NULL;
  int64_t result=-1;
  if (sqlite3_prepare_v2(db->db,query,-1,&s,NULL)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW)
    result=sqlite3_column_int64(s,0);
  sqlite3_finalize(s);
  return result;
}
static void sql(RFStore *db,const char *statement)
{
  if (sqlite3_exec(db->db,statement,NULL,NULL,NULL)!=SQLITE_OK) {
    fprintf(stderr,"%s: %s\n",statement,sqlite3_errmsg(db->db));
    abort();
  }
}
/* Commit worker admission after the polling connection finishes reading the
 * file row. The poll must not combine the old row with the consumed mailbox. */
static int admit_between_reads(unsigned mask,void *context,void *stmt,void *arg)
{
  (void)arg;
  assert(mask==SQLITE_TRACE_PROFILE);
  const char *query=sqlite3_sql(stmt);
  if (query && strstr(query," FROM podcast_files WHERE id=?1")) {
    RFStore *worker=context;
    sql(worker,"BEGIN; UPDATE podcast_files SET state='pending' WHERE id='" ID "';"
      "DELETE FROM podcast_requests WHERE id='" ID "'; COMMIT");
  }
  return 0;
}

static void retry_in_progress(RFStore *db,const char *path)
{
  RFStore worker={0};
  RFMediaCopy copy={0};
  assert(rf_store_open(&worker,path)==SQLITE_OK);
  assert(rf_podcast_copy(db,ID,&copy)==-1);
  assert(rf_podcast_request(db,ID,1));
  assert(scalar(db,"SELECT count(*) FROM podcast_files WHERE state='failed'")==1);
  assert(rf_podcast_copy(db,ID,&copy)==0); /* queued but not yet admitted */
  assert(sqlite3_trace_v2(db->db,SQLITE_TRACE_PROFILE,admit_between_reads,&worker)==SQLITE_OK);
  int result=rf_podcast_copy(db,ID,&copy);
  assert(sqlite3_trace_v2(db->db,0,NULL,NULL)==SQLITE_OK);
  assert(scalar(db,"SELECT count(*) FROM podcast_requests")==0);
  assert(result==0); /* admitted during this poll; still loading */
  sql(db,"UPDATE podcast_files SET state='failed';");
  assert(rf_podcast_copy(db,ID,&copy)==-1); /* a new failure is visible */
  rf_podcast_pin(db,"");
  rf_store_close(&worker);
}

static void wait_for(RFStore *db,const char *query,int64_t expect)
{
  for (int i=0;i<500;++i) {
    if (scalar(db,query)==expect) return;
    SDL_Delay(10);
  }
  fprintf(stderr,"Expected %lld, got %lld: %s\n",(long long)expect,(long long)scalar(db,query),query);
  abort();
}
static void stop_worker(RFMediaWorker *w)
{
  rf_media_worker_stop(w);
  for (int i=0;i<500;++i) {
    if (rf_media_worker_close(w)==RF_MEDIA_OK) return;
    SDL_Delay(10);
  }
  abort();
}

// @relation(RF-SWT-REC-POD-002, scope=range_start, role=Test)
int main(int argc,char **argv)
{
  assert((argc==2 || argc==3) && SDL_Init(SDL_INIT_TIMER)==0);
  RFNocProfile p={0};
  snprintf(p.db,sizeof p.db,"%s/cache.sqlite",argv[1]);
  RFStore db={0};
  assert(rf_store_open(&db,p.db)==SQLITE_OK);
  SDL_AtomicSet(&wifi,-1); SDL_AtomicSet(&online,1); SDL_AtomicSet(&free_mib,512);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  for (int i=0;i<500 && !SDL_AtomicGet(&catalog_calls);++i) SDL_Delay(10);
  assert(SDL_AtomicGet(&catalog_calls)>0 && rf_media_worker_status(w).catalog_ready);
  if (argc==3) {
    SDL_AtomicSet(&wifi,!strcmp(argv[2],"cellular") ? 0 : -1);
    rf_media_worker_foreground(w,0);
  }
  /* Video can start independently. Don't install or use podcast triggers on
   * a cache whose core REC tables have not been created by their owner. */
  assert(scalar(&db,"SELECT count(*) FROM sqlite_master WHERE name LIKE 'podcast_%'")==0);
  sql(&db,"BEGIN IMMEDIATE; CREATE TABLE rec_shows(stage,id,title,active,known,PRIMARY KEY(stage,id));"
    "CREATE TABLE rec_sources(stage,id,PRIMARY KEY(stage,id));"
    "INSERT INTO rec_sources VALUES(0,'show');"
    "CREATE TABLE rec_items(stage,id,source,read,PRIMARY KEY(stage,id));"
    "CREATE TABLE rec_podcasts(stage,id,ref,mime,bytes,duration,artwork,season,episode,read_at,expires,eligible,position,listened,completed,ordinal,PRIMARY KEY(stage,id));"
    "INSERT INTO rec_shows VALUES(0,'show','Fixture',1,1);"
    "INSERT INTO rec_items VALUES(0,'" ID "','show',0);"
    "INSERT INTO rec_podcasts VALUES(0,'" ID "','" REF "','audio/mpeg',5,0,'',0,0,0,0,1,0,0,0,0); COMMIT;");
  const RFSend intent={.module=RF_REC,.operation="read-offline",.thread=ID,.text="pending intent"};
  assert(rf_store_send(&db,&intent)==SQLITE_OK);
  wait_for(&db,"SELECT available FROM podcast_settings",512*1024*1024);
  /* The old preference is off, even in the cellular background fixture. */
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='ready'",1);
  assert(scalar(&db,"SELECT allow_other FROM podcast_settings")==0);
  assert(SDL_AtomicGet(&gets)==1);
  if (argc==3) {
    rf_media_worker_foreground(w,1);
    stop_worker(w);
    rf_store_close(&db);
    SDL_Quit();
    printf("background podcast on %s: OK\n",argv[2]);
    return 0;
  }
  assert(scalar(&db,"SELECT wifi FROM podcast_settings")==-1);
  assert(rf_podcast_setting(&db,"persist",1));
  wait_for(&db,"SELECT persisted FROM podcast_settings",0);
  assert(rf_media_worker_storage(w,RF_STORAGE_REFRESH,NULL)==RF_MEDIA_PENDING);
  for (int i=0;i<400 && rf_media_worker_status(w).storage.pending;++i) SDL_Delay(10);
  RFStorageReport report=rf_media_worker_status(w).storage;
  assert(!report.pending && report.bytes[RF_STORAGE_AUDIO]==5 && report.bytes[RF_STORAGE_REC_VIDEO]==12);
  assert(rf_media_worker_storage(w,RF_STORAGE_NEWS,&report)==RF_MEDIA_INVALID);
  assert(rf_media_worker_storage(w,RF_STORAGE_AUDIO,&report)==RF_MEDIA_PENDING);
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='purged'",1);
  SDL_Delay(250);
  assert(!scalar(&db,"SELECT received FROM podcast_files"));
  /* Both locations were purged. Only a fresh explicit request may wake REC. */
  SDL_AtomicSet(&audio_status,404);
  assert(rf_podcast_request(&db,ID,0));
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='ready'",1);
  SDL_AtomicSet(&audio_status,0);
  for (int i=0;i<400 && !SDL_AtomicGet(&releases);++i) SDL_Delay(10);
  assert(SDL_AtomicGet(&posts)==1 && SDL_AtomicGet(&releases)==1);
  RFMediaCopy copy={0};
  assert(rf_podcast_copy(&db,ID,&copy)==1);
  assert(!strcmp(copy.item.scope,"podcast") && !strcmp(copy.item.id,ID) &&
    !strcmp(copy.representation.scope,"podcast") && !strcmp(copy.representation.id,REF) &&
    !strcmp(copy.revision,REV) && copy.bytes==5);
  /* Cache metadata/progress is not a Downloaded membership change. REPLACE
   * into a non-ready state is, even without recursive DELETE triggers. */
  sql(&db,"PRAGMA recursive_triggers=OFF; BEGIN IMMEDIATE");
  const char *membership="SELECT version FROM rec_snapshot_versions WHERE kind='downloaded'";
  const char *labels="SELECT version FROM rec_snapshot_versions WHERE kind='files'";
  int64_t version=scalar(&db,membership),file_version=scalar(&db,labels);
  assert(version>0 && file_version>0);
  sql(&db,"INSERT OR REPLACE INTO podcast_files SELECT id,ref,version,mime,bytes,received,state,'ignored',"
    "hash,retry,attempt,mode,memory,temporary,was_active,verified FROM podcast_files;");
  assert(scalar(&db,membership)==version && scalar(&db,labels)==file_version);
  /* Revalidation after choosing a cached notes pane makes offline Play
   * available, without changing any Downloaded member. */
  sql(&db,"UPDATE podcast_files SET verified='previous-run' WHERE state='ready'");
  assert(scalar(&db,membership)==version && scalar(&db,labels)==file_version+1);
  sql(&db,"INSERT OR REPLACE INTO podcast_files SELECT id,ref,version,mime,bytes,received,'pending',error,"
    "hash,retry,attempt,mode,memory,temporary,was_active,verified FROM podcast_files;");
  assert(scalar(&db,membership)>version && scalar(&db,labels)>file_version);
  int64_t pending=scalar(&db,membership);
  sql(&db,"UPDATE podcast_files SET state='failed';");
  assert(scalar(&db,membership)==pending && scalar(&db,labels)>file_version+1);
  sql(&db,"UPDATE podcast_files SET ref='old-ref';");
  file_version=scalar(&db,labels);
  sql(&db,"UPDATE podcast_files SET state='ready';");
  assert(scalar(&db,membership)==pending && scalar(&db,labels)==file_version);
  sql(&db,"ROLLBACK");
  assert(scalar(&db,membership)==version);
  SDL_AtomicSet(&online,0);
  sql(&db,"UPDATE rec_items SET read=1; UPDATE rec_podcasts SET eligible=0,read_at=1700000000000,expires=1700086400000");
  SDL_AtomicSet(&second,86399);
  stop_worker(w);
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  assert(rf_podcast_copy(&db,ID,&copy)==1);
  rf_podcast_pin(&db,ID);
  SDL_AtomicSet(&second,86400);
  assert(rf_podcast_copy(&db,ID,&copy)!=1);
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='retired'",1);
  RFMediaLease lease={0};
  assert(rf_media_lease_acquire(NS,&copy,&lease)==RF_MEDIA_OK); /* pin retains bytes */
  rf_media_lease_release(&lease);
  rf_podcast_pin(&db,"");
  wait_for(&db,"SELECT count(*) FROM podcast_files",0);
  assert(rf_podcast_copy(&db,ID,&copy)==0);
  assert(scalar(&db,"SELECT count(*) FROM outbox WHERE operation='read-offline' AND state=0 AND body='pending intent'")==1);
  assert(SDL_AtomicGet(&gets)==2 && SDL_AtomicGet(&consent)==1);

  /* A fresh explicit play at the known deadline can reacquire; that new pin
   * must not resurrect a stale on-disk file or strand the request. */
  SDL_AtomicSet(&online,1);
  SDL_AtomicSet(&second,86401);
  sql(&db,"UPDATE rec_podcasts SET expires=1700086402000");
  assert(rf_podcast_request(&db,ID,0));
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='ready'",1);
  rf_media_worker_foreground(w,0);
  SDL_AtomicSet(&second,86402);
  SDL_AtomicSet(&free_mib,2);
  assert(rf_podcast_request(&db,ID,1));
  rf_media_worker_foreground(w,1);
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='stream'",1);
  assert(rf_podcast_copy(&db,ID,&copy)==1 && !strcmp(copy.representation.scope,"podcast-stream"));
  wait_for(&db,"SELECT usage FROM podcast_settings",0);
  rf_podcast_pin(&db,"");
  wait_for(&db,"SELECT count(*) FROM podcast_files",0);
  assert(SDL_AtomicGet(&posts)==2 && SDL_AtomicGet(&releases)==2);

  /* Reports failure instead of reserving more than the memory adapter cap. */
  SDL_AtomicSet(&large,1);
  assert(rf_podcast_request(&db,ID,1));
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='failed' AND received=0",1);
  assert(rf_podcast_copy(&db,ID,&copy)==-1);
  rf_podcast_pin(&db,"");
  wait_for(&db,"SELECT count(*) FROM podcast_files",0);
  SDL_AtomicSet(&large,0);

  /* Mark-unread makes an item eligible again. A bad complete audio digest
   * must never be playable, even with a bound, structurally valid response. */
  SDL_AtomicSet(&free_mib,512);
  SDL_AtomicSet(&corrupt,1);
  sql(&db,"UPDATE rec_podcasts SET eligible=1,expires=0; UPDATE rec_items SET read=0");
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='failed' AND received=0",1);
  stop_worker(w);
  retry_in_progress(&db,p.db);
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  SDL_AtomicSet(&corrupt,0);
  SDL_AtomicSet(&big,1);
  SDL_AtomicSet(&second,86410);
  assert(rf_podcast_request(&db,ID,0));
  assert(rf_podcast_request(&db,ID,0)); /* coalesce duplicate local requests */
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE received=196608 AND state='failed'",1);
  stop_worker(w);
  int old_gets=SDL_AtomicGet(&gets);
  SDL_AtomicSet(&used_offset,0);
  SDL_AtomicSet(&second,86430);
  SDL_AtomicSet(&big,2);
  SDL_AtomicSet(&invalid_resume,1);
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='pending' AND received=0",1);
  assert(SDL_AtomicGet(&used_offset)==196608 && SDL_AtomicGet(&invalid_resume)==2);
  SDL_AtomicSet(&second,86450);
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='ready' AND received=196611",1);
  assert(SDL_AtomicGet(&gets)==old_gets+3);
  assert(rf_podcast_copy(&db,ID,&copy)==1);

  /* External eviction is discovered through the existing exact-copy API. */
  stop_worker(w);
  RFMediaDisk *disk=NULL;
  assert(rf_media_disk_open(&disk,NS)==RF_MEDIA_OK);
  assert(rf_media_disk_remove(disk,&copy)==RF_MEDIA_OK);
  rf_media_disk_close(disk);
  SDL_AtomicSet(&online,0);
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state IN ('failed','pending') AND received=0",1);
  assert(rf_podcast_copy(&db,ID,&copy)!=1);

  /* A matching partial survives a restart and finishes using the verified
   * prefix from the earlier attempt, rather than downloading it twice. */
  SDL_AtomicSet(&big,1); SDL_AtomicSet(&second,86550); SDL_AtomicSet(&online,1);
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE received=196608 AND state='failed'",1);
  stop_worker(w);
  old_gets=SDL_AtomicGet(&gets);
  SDL_AtomicSet(&used_offset,0); SDL_AtomicSet(&second,86600); SDL_AtomicSet(&big,2);
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='ready' AND received=196611",1);
  assert(SDL_AtomicGet(&used_offset)==196608 && SDL_AtomicGet(&gets)==old_gets+1);
  assert(rf_podcast_copy(&db,ID,&copy)==1);
  stop_worker(w);
  assert(rf_media_disk_open(&disk,NS)==RF_MEDIA_OK);
  assert(rf_media_disk_remove(disk,&copy)==RF_MEDIA_OK);
  rf_media_disk_close(disk);

  /* A reply that raced the last placement disappearing isn't published. */
  SDL_AtomicSet(&late,1); SDL_AtomicSet(&second,86650);
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  for (int i=0;i<500 && !SDL_AtomicGet(&blocked);++i) SDL_Delay(10);
  assert(SDL_AtomicGet(&blocked));
  sql(&db,"UPDATE rec_shows SET active=0");
  SDL_AtomicSet(&late,0);
  wait_for(&db,"SELECT count(*) FROM podcast_files",0);
  assert(rf_podcast_copy(&db,ID,&copy)==0);
  stop_worker(w);

  /* Explicit Play can acquire an expired episode even without a video catalog. */
  SDL_AtomicSet(&big,0);
  sql(&db,"UPDATE rec_shows SET active=1; UPDATE rec_podcasts SET eligible=0,expires=1700086800000;");
  int old_posts=SDL_AtomicGet(&posts);
  old_gets=SDL_AtomicGet(&gets);
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  assert(rf_podcast_request(&db,ID,1));
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='ready'",1);
  assert(rf_podcast_copy(&db,ID,&copy)==1);
  assert(SDL_AtomicGet(&gets)==old_gets && SDL_AtomicGet(&posts)==old_posts+1);
  rf_podcast_pin(&db,"");
  sql(&db,"UPDATE rec_podcasts SET eligible=0,expires=0; UPDATE rec_items SET read=1;");
  wait_for(&db,"SELECT count(*) FROM podcast_files",0);
  assert(rf_podcast_request(&db,ID,1));
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='temporary' AND temporary=1",1);
  assert(SDL_AtomicGet(&gets)==old_gets && SDL_AtomicGet(&posts)==old_posts+2);
  rf_podcast_pin(&db,"");
  wait_for(&db,"SELECT count(*) FROM podcast_files",0);

  /* Revocation on the independent audio endpoint must suspend transfers even
   * when the catalog cannot supply a successful snapshot. */
  /* Queue before starting the worker: an automatic 401 must not race a
   * second explicit request that would replace the failed row. */
  stop_worker(w);
  SDL_AtomicSet(&audio_status,401);
  sql(&db,"UPDATE rec_podcasts SET eligible=1; UPDATE rec_items SET read=0;");
  assert(rf_podcast_request(&db,ID,0));
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='failed' AND error='Podcast access denied'",1);
  wait_for(&db,"SELECT count(*) FROM prefs WHERE key='media-auth-v1' AND value='none'",1);
  assert(rf_media_worker_status(w).access==RF_ACCESS_REJECTED);
  assert(SDL_AtomicGet(&gets)==old_gets+1);
  stop_worker(w);

  /* Offline restart must not turn an explicit rejection into offline replay. */
  SDL_AtomicSet(&online,0);
  assert(rf_media_worker_open(&w,&p,NS)==RF_MEDIA_OK);
  assert(rf_podcast_request(&db,ID,0));
  wait_for(&db,"SELECT count(*) FROM podcast_files WHERE state='pending'",1);
  stop_worker(w);
  assert(SDL_AtomicGet(&gets)==old_gets+1);
  assert(scalar(&db,"SELECT count(*) FROM outbox WHERE operation='read-offline' AND state=0 AND body='pending intent'")==1);
  rf_store_close(&db); SDL_Quit();
  puts("podcast-cache-test ok");
  return 0;
}
// @relation(RF-SWT-REC-POD-002, scope=range_end)
