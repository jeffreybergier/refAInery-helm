#include "noc_worker.h"
#include "noc_platform.h"
#include "noc_outbox.h"
#include "bunk_auth.inc"
#include <SDL.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

// @relation(RF-SWT-BUNK-SYNC, scope=range_start, role=Test)
#define A "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define B "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define C "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define D "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
#define E "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"
#define BOOK "{\"type\":\"book\",\"id\":\"" A "\",\"name\":\"Book\"}"
#define CAL "{\"type\":\"calendar\",\"id\":\"" B "\",\"name\":\"Work\",\"color\":\"#ff0099\"}"
#define CARD(name) "{\"type\":\"contact\",\"id\":\"" C "\",\"parent\":\"" A "\",\"mine\":true,\"name\":\"" name "\",\"sort\":\"a\",\"fields\":[{\"label\":\"Note\",\"value\":\"日本\\nABC\"}]}"
#define EVENT_FIELDS(id,start,end,day,fields) "{\"type\":\"occurrence\",\"id\":\"" id "\",\"parent\":\"" B "\",\"title\":\"Event\",\"location\":\"\",\"start\":\"" start "\",\"end\":\"" end "\",\"allDay\":" day ",\"recurring\":true,\"fields\":[" fields "]}"
#define EVENT(id,start,end,day) EVENT_FIELDS(id,start,end,day,"")
#define TIMED EVENT(D,"2028-02-28T14:30:00Z","2028-02-28T15:00:00Z","false")
#define SPAN EVENT(E,"2027-02-20","2027-03-01","true")
#define NOTE "{\"label\":\"Note\",\"value\":\"Span\"}"
#define CROSSING EVENT_FIELDS(D,"2027-02-20","2027-03-02","true",NOTE)
#define DELETE_CARD "{\"type\":\"contact\",\"id\":\"" C "\",\"deleted\":true}"
#define DELETE_BOOK "{\"type\":\"book\",\"id\":\"" A "\",\"deleted\":true}"
static RFStore store;
static RFNoc noc={"https://fixture.invalid","rfn_" A,NULL,NULL};
void *rf_noc_reads_create(void) { return NULL; }
void rf_noc_reads_destroy(void *reads) { assert(!reads); }
static RFCivil today={2028,2,29};
static const char *zone="Asia/Tokyo", *encoded="Asia%2FTokyo", *until="2030-03-01";
static char expected[512], reply[20000];
static int calls, status;
static RFStore *revoke_store;
static const char *from="2027-02-28";
/* Exercise the real scheduler and two SQLite owners without opening a
 * socket or reading a configured profile. Hold the continuation in flight. */
static SDL_sem *waiting,*resume,*catalog,*opened;
enum { OTHER_FORBIDDEN=1, OTHER_UNAUTHORIZED, BUNK_FORBIDDEN, BUNK_REMOVED };
enum { NATIVE_PAT, LOCAL_WEB, PROTECTED_WEB };
static SDL_atomic_t denied;
static int pages, scope;
static SDL_atomic_t scheduled;
int rf_noc_platform_init(void) { return 1; }
void rf_noc_platform_shutdown(void) {}
int rf_noc_profile_load(RFNocProfile *p,const char *file)
{
  strcpy(p->db,file);
  strcpy(p->origin,"https://worker.invalid");
  if (scope==NATIVE_PAT) strcpy(p->pat,"rfn_" A);
  p->bunk_session=scope==PROTECTED_WEB;
  return 1;
}
void rf_noc_profile_clear(RFNocProfile *p) { *p=(RFNocProfile){0}; }
int rf_noc_display_zone(char name[128]) { SDL_AtomicIncRef(&scheduled); strcpy(name,"America/New_York"); return 1; }

static int worker_request(const char *path,RFResponse *r)
{
  int bunk=!strncmp(path,"/api/bunk/",10);
  int code=SDL_AtomicGet(&denied);
  if (!strncmp(path,"/api/rec/sync?",14) && (scope==LOCAL_WEB || code==BUNK_REMOVED))
    SDL_SemPost(catalog);
  if (scope==LOCAL_WEB) { assert(!bunk); return 0; }
  if (code) {
    if (bunk && code==BUNK_REMOVED) {
      SDL_SemPost(waiting);
      assert(SDL_SemWaitTimeout(resume,5000)==0);
    }
    if (bunk==(code==BUNK_REMOVED || code==BUNK_FORBIDDEN)) {
      r->status=code==BUNK_REMOVED ? 404 : code==OTHER_UNAUTHORIZED ? 401 : 403;
      observe_status(r->status);
      return 1;
    }
    return 0;
  }
  if (!bunk) return 0;
  char first[11],end[11],wire[2048];
  RFCivil local=rf_date_today();
  rf_date_format(rf_date_add_months(local,-12),first);
  rf_date_format(rf_date_add_days(rf_date_add_months(local,24),1),end);
  assert(strstr(path,"zone=America%2FNew_York"));
  if (++pages==2) {
    assert(strstr(path,"&cursor=" A));
    SDL_SemPost(waiting);
    assert(SDL_SemWaitTimeout(resume,5000)==0);
  } else assert(pages==1 && !strstr(path,"cursor"));
  snprintf(wire,sizeof wire,"{\"from\":\"%s\",\"until\":\"%s\",\"zone\":\"America/New_York\","
    "\"cursor\":\"%s\",\"reset\":%s,\"more\":%s,\"rows\":[%s]}",first,end,pages==1?A:B,
    pages==1?"true":"false",pages==1?"true":"false",pages==1?BOOK:CARD("Worker"));
  *r=(RFResponse){200,strdup(wire),strlen(wire)};
  return 1;
}
int rf_noc_request(const RFNoc *n,const char *path,const char *body,RFResponse *r)
{
  if (opened && body && !strcmp(path,"/api/requests")) {
    assert(strstr(body,"\"goal\":\"Queued before startup\""));
    const char ack[]="{\"status\":\"queued\"}";
    *r=(RFResponse){202,strdup(ack),sizeof ack-1};
    return 1;
  }
  if (waiting) return worker_request(path,r);
  assert(n==&noc && !body && !strcmp(path,expected));
  ++calls;
  if (revoke_store) {
    assert(rf_bunk_invalidate(revoke_store));
    revoke_store=NULL;
  }
  if (!status) return 0;
  *r=(RFResponse){status,strdup(reply),strlen(reply)};
  return 1;
}
int rf_noc_request_kind(const RFNoc *n,const char *path,const char *kind,const char *body,RFResponse *r)
{
  (void)n; (void)path; (void)kind; (void)body; (void)r; abort();
}
void rf_noc_response_free(RFResponse *r) { free(r->data); }
static int step(const char *cursor,int code,const char *next,int reset,int more,const char *rows)
{
  int before=calls;
  status=code;
  snprintf(expected,sizeof expected,"/api/bunk/sync?from=%s&until=%s&zone=%s%s%s",
    from,until,encoded,*cursor?"&cursor=":"",cursor);
  snprintf(reply,sizeof reply,"{\"from\":\"%s\",\"until\":\"%s\",\"zone\":\"%s\",\"cursor\":\"%s\",\"reset\":%s,\"more\":%s,\"rows\":[%s]}",
    from,until,zone,next,reset?"true":"false",more?"true":"false",rows);
  int result=rf_bunk_sync(&noc,&store,today,zone);
  assert(calls==before+1);
  return result;
}
static int check(const char *query)
{
  sqlite3_stmt *q=NULL;
  assert(sqlite3_prepare_v2(store.db,query,-1,&q,NULL)==SQLITE_OK);
  int ok=sqlite3_step(q)==SQLITE_ROW ? sqlite3_column_int(q,0) : 0;
  sqlite3_finalize(q);
  return ok;
}
static void wait_refresh(RFNocWorker *worker)
{
  for (int i=0;i<500 && rf_noc_status(worker).refreshing;i++) SDL_Delay(10);
  assert(!rf_noc_status(worker).refreshing);
}

static void worker_test(const char *file)
{
  assert(SDL_Init(SDL_INIT_EVENTS)==0);
  waiting=SDL_CreateSemaphore(0); resume=SDL_CreateSemaphore(0);
  catalog=SDL_CreateSemaphore(0);
  assert(catalog);
  RFNocWorker *worker=NULL;
  char path[128];
  assert(waiting && resume && rf_noc_worker_config(&worker,file,path,sizeof path)==1);
  assert(rf_noc_worker_start(worker));
  assert(SDL_SemWaitTimeout(waiting,5000)==0);
  assert(check("SELECT NOT ready AND NOT failed AND NOT EXISTS(SELECT * FROM bunk_books) FROM bunk_meta"));
  unsigned before=rf_noc_worker_revision(worker);
  SDL_SemPost(resume);
  for (int i=0;i<500 && rf_noc_worker_revision(worker)==before;i++) SDL_Delay(10);
  assert(check("SELECT name='Worker' FROM bunk_contacts"));
  RFSyncStatus published=rf_noc_status(worker);
  assert(published.bunk_eligible && published.bunk.state==RF_CURRENT && published.bunk.success);
  /* Resource denial from another module is not session revocation. */
  SDL_AtomicSet(&denied,OTHER_FORBIDDEN);
  rf_noc_refresh(worker);
  wait_refresh(worker);
  assert(!rf_noc_bunk_revoked(worker) && check("SELECT name='Worker' FROM bunk_contacts"));
  /* A removed capability must hide before SQLite can take a writer lock. */
  SDL_AtomicSet(&denied,BUNK_REMOVED);
  rf_noc_refresh(worker);
  assert(SDL_SemWaitTimeout(waiting,5000)==0);
  assert(sqlite3_exec(store.db,"BEGIN IMMEDIATE",NULL,NULL,NULL)==SQLITE_OK);
  SDL_SemPost(resume);
  for (int i=0;i<150 && !rf_noc_bunk_revoked(worker);i++) SDL_Delay(10);
  assert(rf_noc_bunk_revoked(worker) && check("SELECT ready FROM bunk_meta"));
  assert(rf_noc_status(worker).bunk_disabled);
  /* REC runs after the BUNK turn: the first purge has now failed busy. */
  assert(SDL_SemWaitTimeout(catalog,5000)==0);
  assert(rf_noc_bunk_revoked(worker) && check("SELECT ready FROM bunk_meta"));
  assert(sqlite3_exec(store.db,"COMMIT",NULL,NULL,NULL)==SQLITE_OK);
  for (int i=0;i<500 && check("SELECT ready FROM bunk_meta");i++) SDL_Delay(10);
  assert(check("SELECT NOT ready AND NOT EXISTS(SELECT * FROM bunk_contacts) FROM bunk_meta"));
  assert(rf_noc_bunk_revoked(worker));
  wait_refresh(worker);
  pages=0;
  SDL_AtomicSet(&denied,0);
  rf_noc_refresh(worker);
  assert(SDL_SemWaitTimeout(waiting,5000)==0);
  assert(rf_noc_bunk_revoked(worker) && check("SELECT NOT ready FROM bunk_meta"));
  SDL_SemPost(resume);
  for (int i=0;i<500 && rf_noc_bunk_revoked(worker);i++) SDL_Delay(10);
  assert(!rf_noc_bunk_revoked(worker) && check("SELECT name='Worker' FROM bunk_contacts"));
  /* Exercise the sibling transport thread's watch, not the UI's media state. */
  RFNocProfile sibling=*rf_noc_worker_profile(worker);
  assert(rf_noc_watch_auth(&sibling.session_watch));
  observe_status(403);
  assert(!rf_noc_bunk_revoked(worker));
  observe_status(401);
  assert(rf_noc_bunk_revoked(worker));
  assert(rf_noc_status(worker).bunk.state==RF_UNAUTHORIZED);
  assert(rf_noc_watch_auth(NULL));
  for (int i=0;i<500 && check("SELECT ready FROM bunk_meta");i++) SDL_Delay(10);
  assert(check("SELECT NOT ready FROM bunk_meta"));
  rf_noc_worker_close(worker);

  const int denials[]={BUNK_FORBIDDEN,OTHER_UNAUTHORIZED};
  for (size_t i=0;i<sizeof denials/sizeof *denials;i++) {
    pages=0;
    SDL_AtomicSet(&denied,0);
    assert(rf_noc_worker_config(&worker,file,path,sizeof path)==1);
    assert(rf_noc_worker_start(worker));
    assert(SDL_SemWaitTimeout(waiting,5000)==0);
    SDL_SemPost(resume);
    for (int i=0;i<500 && !check("SELECT ready FROM bunk_meta");i++) SDL_Delay(10);
    assert(check("SELECT name='Worker' FROM bunk_contacts"));
    before=rf_noc_worker_revision(worker);
    SDL_AtomicSet(&denied,denials[i]);
    rf_noc_refresh(worker);
    for (int i=0;i<500 && (!rf_noc_bunk_revoked(worker) || check("SELECT ready FROM bunk_meta"));i++) SDL_Delay(10);
    assert(rf_noc_bunk_revoked(worker) && rf_noc_worker_revision(worker)!=before);
    assert(check("SELECT NOT ready AND NOT EXISTS(SELECT * FROM bunk_contacts) FROM bunk_meta"));
    rf_noc_worker_close(worker);
  }
  /* Without a PAT or explicit web grant, even manual polls skip BUNK. */
  scope=LOCAL_WEB;
  SDL_AtomicSet(&scheduled,0);
  assert(rf_noc_worker_config(&worker,file,path,sizeof path)==1);
  assert(rf_noc_worker_start(worker));
  assert(SDL_SemWaitTimeout(catalog,5000)==0);
  rf_noc_refresh(worker);
  wait_refresh(worker);
  assert(SDL_SemWaitTimeout(catalog,5000)==0);
  rf_noc_worker_close(worker);
  assert(!SDL_AtomicGet(&scheduled));
  scope=PROTECTED_WEB;
  assert(rf_noc_worker_config(&worker,file,path,sizeof path)==1);
  assert(rf_noc_bunk_eligible(worker) && !*rf_noc_worker_profile(worker)->pat);
  rf_noc_worker_close(worker);
  SDL_DestroySemaphore(catalog);
  SDL_DestroySemaphore(resume); SDL_DestroySemaphore(waiting);
  SDL_Quit();
}
static void open_attempt(const char *stage)
{
  if (!strcmp(stage,"migrated")) SDL_SemPost(opened);
}

typedef struct { RFNocWorker *worker; SDL_sem *done; } CloseNoc;

static int close_noc(void *context)
{
  CloseNoc *close=context;
  rf_noc_worker_close(close->worker);
  return SDL_SemPost(close->done);
}

static void noc_startup_under_schema_lock(const char *file)
{
  assert(SDL_Init(SDL_INIT_EVENTS)==0);
  assert(rf_noc_outbox_init(&store));
  assert(rf_noc_queue(&store,RF_FLOOR,"","Queued before startup",NULL));
  assert(rf_store_draft_set(&store,RF_FLOOR,"","Unsent draft")==SQLITE_OK);
  RFStore peer={0};
  assert(rf_store_connect(&peer,file)==SQLITE_OK);
  assert(sqlite3_busy_timeout(store.db,0)==SQLITE_OK);
  scope=LOCAL_WEB;
  opened=SDL_CreateSemaphore(0); catalog=SDL_CreateSemaphore(0);
  waiting=SDL_CreateSemaphore(0); /* Offline fixture transport. */
  assert(opened && catalog && waiting);
  rf_store_trace=open_attempt;
  for (int stop=0;stop<=1;++stop) {
    RFNocWorker *worker=NULL;
    char path[128], draft[64];
    assert(rf_noc_worker_config(&worker,file,path,sizeof path)==1);
    /* Commit/release only after the real worker has tried opening under WAL DDL. */
    assert(rf_store_begin(&peer)==SQLITE_OK);
    assert(sqlite3_exec(peer.db,stop ? "DROP TABLE startup_barrier" : "CREATE TABLE startup_barrier(x)",
                        NULL,NULL,NULL)==SQLITE_OK);
    assert(rf_noc_worker_start(worker));
    assert(SDL_SemWaitTimeout(opened,2000)==0);
    assert(SDL_SemWaitTimeout(opened,2000)==0); /* The first BUSY must not stop startup. */
    assert(!rf_noc_status(worker).stopped);
    assert(SDL_SemTryWait(catalog)==SDL_MUTEX_TIMEDOUT);
    assert(rf_store_draft_get(&store,RF_FLOOR,"",draft,sizeof draft)==SQLITE_OK &&
           !strcmp(draft,"Unsent draft"));
    if (stop) {
      /* Join without giving the worker the writer slot. */
      CloseNoc close={worker,SDL_CreateSemaphore(0)};
      assert(close.done);
      SDL_Thread *closing=SDL_CreateThread(close_noc,"close NOC",&close);
      assert(closing && SDL_SemWaitTimeout(close.done,2000)==0);
      SDL_WaitThread(closing,NULL);
      SDL_DestroySemaphore(close.done);
      assert(rf_store_rollback(&peer)==SQLITE_OK);
      assert(rf_store_draft_set(&store,RF_FLOOR,"","Draft after release")==SQLITE_OK);
    } else {
      assert(!rf_noc_queue(&store,RF_FLOOR,"",draft,NULL));
      assert(check("SELECT count(*)=1 FROM outbox WHERE state=0 AND body='Queued before startup'"));
      assert(rf_store_commit(&peer)==SQLITE_OK);
      assert(SDL_SemWaitTimeout(catalog,5000)==0);
      assert(check("SELECT count(*)=1 FROM outbox WHERE state=3 AND body='Queued before startup'"));
      rf_noc_worker_close(worker);
    }
    while (SDL_SemTryWait(opened)==0) {} /* Discard attempts before the next worker. */
    while (SDL_SemTryWait(catalog)==0) {}
  }
  rf_store_trace=NULL;
  SDL_DestroySemaphore(opened); opened=NULL;
  SDL_DestroySemaphore(catalog); catalog=NULL;
  SDL_DestroySemaphore(waiting); waiting=NULL;
  rf_store_close(&peer);
  SDL_Quit();
}

int main(void)
{
  char file[]="/tmp/helm-bunk-XXXXXX";
  int fd=mkstemp(file);
  assert(fd>=0); close(fd);
  assert(rf_store_open(&store,file)==SQLITE_OK);
  assert(check("SELECT NOT ready AND NOT failed FROM bunk_meta"));
  assert(step("",0,"",0,0,"")==-1);
  assert(check("SELECT NOT ready AND failed FROM bunk_meta"));
  assert(step("",200,A,1,1,BOOK "," CARD("Old"))==2);
  assert(check("SELECT count(*)=0 FROM bunk_contacts"));
  assert(step(A,200,B,0,0,CAL "," TIMED "," SPAN)==1);
  assert(check("SELECT ready AND NOT failed AND NOT stale AND last_day='2030-02-28' FROM bunk_meta"));
  assert(check("SELECT first_day=last_day AND first_day='2028-02-28' AND start_time='23:30' AND end_time='00:00' FROM bunk_occurrences WHERE NOT all_day"));
  assert(check("SELECT last_day='2027-02-28' FROM bunk_occurrences WHERE all_day"));
  assert(check("SELECT value='日本'||char(10)||'ABC' FROM bunk_fields WHERE ordinal=0"));
  int reads=calls;
  RFRoute link={.kind=LINK_CONTACT,.id={C}};
  assert(!rf_noc_resolve(&noc,&store,&link,0));
  link.kind=LINK_OCCURRENCE;
  assert(!rf_noc_resolve(&noc,&store,&link,0));
  assert(calls==reads);
  RFSend send={.module=RF_BUNK,.operation="bunk-outbox",.thread=C,.text="Not a destination"};
  assert(!rf_noc_history(&noc,&store,RF_BUNK,C) && calls==reads);
  assert(rf_store_thread(&store,RF_BUNK,C,0,"Not a thread")==SQLITE_RANGE);
  assert(rf_store_entry(&store,RF_BUNK,C,D,0,"Author","Not an entry")==SQLITE_RANGE);
  assert(rf_store_send(&store,&send)==SQLITE_RANGE);
  assert(check("SELECT NOT EXISTS(SELECT * FROM outbox)"));
  assert(step(B,200,C,0,1,CARD("New"))==2);
  assert(step(C,0,"",0,0,"")==-1);
  assert(check("SELECT ready AND stale AND NOT failed FROM bunk_meta"));
  assert(check("SELECT name='Old' FROM bunk_contacts"));
  assert(step(B,200,C,0,1,CARD("New"))==2);
  rf_store_close(&store);
  assert(rf_store_open(&store,file)==SQLITE_OK);
  assert(check("SELECT name='Old' FROM bunk_contacts"));
  assert(step(B,200,C,0,1,CARD("New"))==2);
  assert(step(C,200,D,0,0,"")==1);
  assert(check("SELECT name='New' AND mine FROM bunk_contacts"));
  assert(step(D,200,D,0,0,"")==0);
  /* The server can rotate a version on a no-op read. */
  int revision=check("SELECT revision FROM bunk_meta");
  assert(step(D,200,A,0,0,"")==0);
  assert(check("SELECT revision FROM bunk_meta")==revision);
  assert(step(A,200,D,0,0,"")==0);
  assert(step(D,200,E,0,0,"{\"type\":\"occurrence\",\"id\":\"" C "\",\"deleted\":true}")==-1);
  assert(check("SELECT count(*)=1 FROM bunk_fields"));
  assert(step(D,200,E,1,0,CARD("Orphan"))==-1);
  assert(step(D,200,E,0,0,EVENT(D,"2028-02-30","2028-03-02","true"))==-1);
  assert(step(D,200,E,0,0,DELETE_CARD)==1);
  assert(check("SELECT NOT EXISTS(SELECT * FROM bunk_contacts) AND NOT EXISTS(SELECT * FROM bunk_fields)"));
  assert(step(E,200,A,1,0,BOOK "," CARD("Restart"))==1);
  assert(check("SELECT count(*)=0 FROM bunk_occurrences"));
  assert(step(A,200,C,0,1,CARD("Old zone"))==2);
  zone="America/New_York"; encoded="America%2FNew_York";
  assert(!setenv("TZ",zone,1)); tzset();
  assert(step("",200,B,1,0,CAL "," EVENT(D,"2028-03-12T06:30:00Z","2028-03-12T07:30:00Z","false"))==1);
  assert(check("SELECT start_time='01:30' AND end_time='03:30' FROM bunk_occurrences"));
  assert(check("SELECT NOT EXISTS(SELECT * FROM bunk_contacts)"));
  today.day=28;
  /* Leap-day clamping can yield identical bounds on adjacent dates. */
  assert(step(B,200,C,0,1,BOOK)==2);
  assert(step(C,403,"",0,0,"")==-3);
  assert(check("SELECT NOT ready AND NOT EXISTS(SELECT * FROM bunk_occurrences) FROM bunk_meta"));
  assert(step("",200,A,1,0,BOOK "," CAL)==1);
  assert(sqlite3_exec(store.db,"INSERT INTO bunk_hidden VALUES('" B "');INSERT INTO bunk_week VALUES(1,1);",
    NULL,NULL,NULL)==SQLITE_OK);
  assert(step(A,403,"",0,0,"")==-3);
  assert(check("SELECT count(*)=1 FROM bunk_hidden"));
  assert(step("",200,A,1,0,BOOK "," CAL)==1);
  assert(check("SELECT count(*)=1 FROM bunk_week"));
  assert(step(A,403,"",0,0,"")==-3);
  noc.pat="rfn_" B;
  assert(step("",0,"",0,0,"")==-1);
  assert(check("SELECT NOT ready AND NOT EXISTS(SELECT * FROM bunk_books) FROM bunk_meta"));
  assert(check("SELECT NOT EXISTS(SELECT * FROM bunk_hidden) AND NOT EXISTS(SELECT * FROM bunk_week)"));
  assert(step("",200,A,1,0,BOOK)==1);
  assert(step(A,401,"",0,0,"")==-3);
  assert(step("",200,B,1,0,"")==1);
  assert(check("SELECT ready AND NOT failed FROM bunk_meta"));
  assert(step(B,200,C,0,0,BOOK "," CAL "," CROSSING)==1);
  assert(step(C,200,D,0,0,EVENT_FIELDS(E,"2027-02-20","2027-03-01","true",NOTE))==1);
  assert(step(D,200,E,0,1,CARD("Old window"))==2);
  today=(RFCivil){2028,3,1};
  from="2027-03-01"; until="2030-03-02";
  /* Discard the old continuation, not the committed cursor. An empty
   * response with the same cursor still has new coverage to publish. */
  revision=check("SELECT revision FROM bunk_meta");
  assert(step(D,200,D,0,0,"")==1);
  assert(check("SELECT first_day='2027-03-01' AND last_day='2030-03-01' AND NOT stale FROM bunk_meta"));
  assert(check("SELECT revision FROM bunk_meta")==revision+1);
  assert(check("SELECT cursor='" D "' FROM bunk_version"));
  assert(check("SELECT count(*)=1 AND min(id)='" D "' FROM bunk_occurrences"));
  assert(check("SELECT count(*)=1 AND min(id)='" D "' FROM bunk_fields"));
  assert(check("SELECT NOT EXISTS(SELECT * FROM bunk_contacts)"));
  assert(step(D,200,E,0,1,CARD("Superseded"))==2);
  today.day=2;
  from="2027-03-02"; until="2030-03-03";
  assert(step(D,0,"",0,0,"")==-1);
  assert(check("SELECT stale AND last_day='2030-03-01' FROM bunk_meta"));
  assert(check("SELECT cursor='" D "' FROM bunk_version"));
  assert(check("SELECT count(*)=1 FROM bunk_occurrences"));
  assert(check("SELECT count(*)=1 FROM bunk_fields"));
  /* A failed final publication must roll back expiry as well as the delta. */
  assert(step(D,200,E,0,1,DELETE_BOOK)==2);
  assert(check("SELECT count(*)=1 FROM bunk_occurrences"));
  assert(step(E,200,A,0,0,CARD("Orphan"))==-1);
  assert(check("SELECT stale AND last_day='2030-03-01' FROM bunk_meta"));
  assert(check("SELECT cursor='" D "' FROM bunk_version"));
  assert(check("SELECT count(*)=1 FROM bunk_books"));
  assert(check("SELECT count(*)=1 FROM bunk_occurrences"));
  assert(check("SELECT count(*)=1 FROM bunk_fields"));
  /* NOC may have expired the old cursor; commit only the complete reset. */
  assert(step(D,200,A,1,1,BOOK)==2);
  assert(check("SELECT stale AND last_day='2030-03-01' FROM bunk_meta"));
  assert(check("SELECT count(*)=1 FROM bunk_occurrences"));
  assert(check("SELECT count(*)=1 FROM bunk_fields"));
  assert(step(A,200,D,0,0,CARD("Private"))==1);
  assert(check("SELECT first_day='2027-03-02' AND last_day='2030-03-02' AND NOT stale FROM bunk_meta"));
  assert(check("SELECT NOT EXISTS(SELECT * FROM bunk_occurrences)"));
  assert(check("SELECT count(*)=1 AND min(id)='" C "' FROM bunk_fields"));
  assert(step(D,200,E,0,0,"{\"id\":\"" C "\",\"type\":\"contact\",\"deleted\":true,\"deleted\":false}")==-1);
  assert(check("SELECT name='Private' FROM bunk_contacts"));
  RFStore other;
  assert(rf_store_open(&other,file)==SQLITE_OK);
  revoke_store=&other;
  assert(step(D,200,E,1,0,BOOK "," CARD("Delayed"))==-1);
  assert(check("SELECT NOT ready AND NOT EXISTS(SELECT * FROM bunk_contacts) FROM bunk_meta"));
  /* A different SQLite connection can revoke between pages as well. */
  assert(step("",200,A,1,1,BOOK)==2);
  assert(rf_bunk_invalidate(&other));
  assert(step("",200,B,1,0,"")==1);
  assert(check("SELECT NOT EXISTS(SELECT * FROM bunk_books)"));
  assert(rf_bunk_invalidate(&store));
  rf_store_close(&other);
  assert(step("",200,B,1,0,BOOK)==1);
  noc.origin="https://other.invalid";
  assert(rf_bunk_sync(&noc,&store,today,"")==-1);
  assert(check("SELECT NOT ready AND NOT EXISTS(SELECT * FROM bunk_books) FROM bunk_meta"));
  assert(step("",200,B,1,0,BOOK)==1);
  noc.pat=NULL;
  assert(rf_bunk_sync(&noc,&store,today,zone)==-3);
  assert(check("SELECT NOT ready AND NOT EXISTS(SELECT * FROM bunk_books) FROM bunk_meta"));
  noc.pat="rfn_" B;
  assert(step("",200,B,1,0,BOOK)==1);
  assert(step(B,404,"",0,0,"")==-2);
  assert(check("SELECT NOT ready FROM bunk_meta"));
  char batch[16384]={0};
  size_t n=0;
  for (int i=0;i<101;i++)
    n+=(size_t)snprintf(batch+n,sizeof batch-n,"%s{\"type\":\"book\",\"id\":\"%064x\",\"name\":\"Fixture\"}",i?",":"",i);
  assert(step("",200,A,1,0,batch)==-1);
  *strrchr(batch,'{')=0;
  batch[strlen(batch)-1]=0;
  assert(step("",200,A,1,0,batch)==1);
  assert(check("SELECT count(*)=100 FROM bunk_books"));
  assert(rf_bunk_invalidate(&store));
  worker_test(file);
  noc_startup_under_schema_lock(file);
  rf_store_close(&store); unlink(file);
  puts("bunk-sync-test ok");
}
// @relation(RF-SWT-BUNK-SYNC, scope=range_end)
