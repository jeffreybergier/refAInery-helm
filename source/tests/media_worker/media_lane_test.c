#include "media_worker.h"
#include "media_wire.h"
#include "media_storage.h"
#include <SDL.h>
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>

static SDL_atomic_t online, pulls, writes, starts, progress, clears, revoked, acquiring;
static SDL_atomic_t resume_fixture, first_slice, bad_etag, tail_slices;
static char original_start[4097];
static const RFMediaKey video={"rec","ytv_fixture"};
static const RFMediaCopy copy={.item={"rec","ytv_fixture"},.representation={"rec","rcf_fixture"},
  .revision="rv_fixture",.mime="video/mp4",.bytes=3};
static const char snapshot[]="{\"cursor\":null,\"next\":null,\"rows\":["
  "{\"type\":\"status\",\"kind\":\"sync\",\"state\":\"current\",\"lastAttemptAt\":null,\"lastSuccessAt\":null,"
  "\"nextEligibleAt\":null,\"failure\":null,\"historyEpoch\":7,\"completeBytes\":3,\"incompleteBytes\":0},"
  "{\"type\":\"video\",\"id\":\"ytv_fixture\",\"title\":\"Local fixture\",\"channel\":null,\"durationMs\":600000,"
  "\"publishedAt\":null,\"artworkId\":null,\"availability\":\"available\",\"file\":{\"id\":\"rcf_fixture\","
  "\"revision\":\"rv_fixture\",\"mime\":\"video/mp4\",\"total\":3},"
  "\"view\":{\"version\":0,\"viewed\":false,\"completed\":false,\"positionMs\":null}}]}";

static const char pending_snapshot[]="{\"cursor\":null,\"next\":null,\"rows\":["
  "{\"type\":\"status\",\"kind\":\"sync\",\"state\":\"current\",\"lastAttemptAt\":null,\"lastSuccessAt\":null,"
  "\"nextEligibleAt\":null,\"failure\":null,\"historyEpoch\":7,\"completeBytes\":0,\"incompleteBytes\":0},"
  "{\"type\":\"status\",\"kind\":\"job\",\"id\":\"rcj_fixture\",\"videoId\":\"ytv_fixture\",\"state\":\"processing\","
  "\"bytes\":3,\"total\":3,\"etaSeconds\":null,\"failure\":null,\"updatedAt\":\"2026-01-01T00:00:00.000Z\"},"
  "{\"type\":\"video\",\"id\":\"ytv_fixture\",\"title\":null,\"channel\":null,\"durationMs\":null,"
  "\"publishedAt\":null,\"artworkId\":null,\"availability\":\"available\",\"file\":null,"
  "\"view\":{\"version\":0,\"viewed\":false,\"completed\":false,\"positionMs\":null}}]}";

int rf_noc_request(const RFNoc *n,const char *path,const char *json,RFResponse *r)
{
  (void)n;
  assert(!json);
  if (!SDL_AtomicGet(&online)) return 0;
  assert(!strcmp(path,"/api/context") || !strcmp(path,"/api/rec/catalog"));
  if (SDL_AtomicGet(&revoked)) { r->status=401; return 1; }
  const char *body=!strcmp(path,"/api/context") ? (SDL_AtomicGet(&writes) ? "{\"writes\":true}" : "{\"writes\":false}") :
    SDL_AtomicGet(&acquiring) ? pending_snapshot : snapshot;
  char large[sizeof snapshot+20];
  if (body==snapshot && SDL_AtomicGet(&resume_fixture)) {
    const char *field=strstr(body,"\"total\":3");
    assert(field);
    snprintf(large,sizeof large,"%.*s\"total\":%u%s",(int)(field-body),body,RF_MEDIA_CHUNK_MAX+3,field+9);
    body=large;
  }
  r->status=200; r->length=strlen(body); r->data=malloc(r->length+1);
  assert(r->data); memcpy(r->data,body,r->length+1);
  return 1;
}
int rf_noc_request_kind(const RFNoc *n,const char *p,const char *k,const char *j,RFResponse *r)
{
  (void)n;
  assert(SDL_AtomicGet(&writes) && SDL_AtomicGet(&online));
  assert(!strcmp(p,"/api/rec/control") && !strcmp(k,"rec-control"));
  cJSON *root=cJSON_Parse(j);
  assert(root);
  const char *action=cJSON_GetObjectItemCaseSensitive(root,"action")->valuestring;
  const char *op=cJSON_GetObjectItemCaseSensitive(root,"operationId")->valuestring;
  char body[512];
  if (!strcmp(action,"clear")) {
    assert(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(root,"id")));
    assert(cJSON_GetObjectItemCaseSensitive(root,"historyEpoch")->valueint==7);
    SDL_AtomicAdd(&clears,1);
    snprintf(body,sizeof body,"{\"operationId\":\"%s\",\"action\":\"clear\",\"id\":null,\"outcome\":\"accepted\","
        "\"jobId\":null,\"viewVersion\":null,\"historyEpoch\":8}",op);
  } else {
    assert(!strcmp(action,"view"));
    const char *event=cJSON_GetObjectItemCaseSensitive(root,"event")->valuestring;
    const char *play=cJSON_GetObjectItemCaseSensitive(root,"playId")->valuestring;
    int base=cJSON_GetObjectItemCaseSensitive(root,"baseVersion")->valueint;
    assert(cJSON_GetObjectItemCaseSensitive(root,"historyEpoch")->valueint==7);
    if (!strcmp(event,"progress")) {
      assert(base==1);
      assert(strstr(original_start,play));
      SDL_AtomicAdd(&progress,1);
      r->status=409;
      cJSON_Delete(root);
      return 1;
    }
    assert(!strcmp(event,"start") && !strcmp(op,play) && base==0);
    if (!SDL_AtomicGet(&starts)) {
      strcpy(original_start,j);
      SDL_AtomicAdd(&starts,1);
      cJSON_Delete(root);
      return 0; /* REC may have accepted; no response reached HELM. */
    }
    assert(!strcmp(j,original_start));
    SDL_AtomicAdd(&starts,1);
    snprintf(body,sizeof body,"{\"operationId\":\"%s\",\"action\":\"view\",\"id\":\"ytv_fixture\",\"outcome\":\"accepted\","
        "\"jobId\":null,\"viewVersion\":1,\"historyEpoch\":7}",op);
  }
  cJSON_Delete(root);
  r->status=200; r->length=strlen(body); r->data=malloc(r->length+1);
  assert(r->data); memcpy(r->data,body,r->length+1);
  return 1;
}
void rf_noc_response_free(RFResponse *r) { free(r->data); }
void rf_noc_profile_clear(RFNocProfile *p) { *p=(RFNocProfile){0}; }
int rf_noc_media_get(const RFNoc *n,const char *path,const char *range,const char *tag,unsigned char *body,
    size_t cap,RFNocMediaResponse *out,RFNocMediaCancelled cancel,void *context)
{
  (void)n;
  assert(!strcmp(path,"/api/rec/file?id=rcf_fixture&revision=rv_fixture"));
  assert(!strcmp(tag,"\"rv_fixture\"") && cap>=3);
  if (cancel(context) || !SDL_AtomicGet(&online)) return 0;
  if (SDL_AtomicGet(&resume_fixture)) {
    *out=(RFNocMediaResponse){.status=206,.etag="\"rv_fixture\"",.content_type="video/mp4"};
    if (!SDL_AtomicGet(&first_slice)) {
      assert(!strcmp(range,"bytes=0-262143") && cap==RF_MEDIA_CHUNK_MAX);
      memset(body,'x',cap);
      out->length=cap;
      strcpy(out->content_range,"bytes 0-262143/262147"); strcpy(out->content_length,"262144");
      SDL_AtomicAdd(&first_slice,1);
      SDL_AtomicSet(&online,0);
    } else {
      assert(!strcmp(range,"bytes=262144-262146") && cap>=3);
      memcpy(body,"abc",3);
      out->length=3;
      strcpy(out->content_range,"bytes 262144-262146/262147"); strcpy(out->content_length,"3");
      if (SDL_AtomicGet(&bad_etag)) strcpy(out->etag,"\"rv_replacement\"");
      SDL_AtomicAdd(&tail_slices,1);
    }
    return 1;
  }
  assert(!strcmp(range,"bytes=0-2"));
  SDL_AtomicAdd(&pulls,1);
  memcpy(body,"abc",3);
  *out=(RFNocMediaResponse){.status=206,.length=3,.content_range="bytes 0-2/3",.etag="\"rv_fixture\"",
      .content_type="video/mp4",.content_length="3"};
  return 1;
}

static void close_worker(RFMediaWorker *w)
{
  rf_media_worker_stop(w);
  for (int tries=0;tries<500;++tries) {
    if (rf_media_worker_close(w)==RF_MEDIA_OK) return;
    SDL_Delay(10);
  }
  assert(!"worker did not close");
}

static void post(RFMediaWorker *w,RFMediaRequest request)
{
  uint64_t ticket=0;
  assert(rf_media_worker_post(w,&request,&ticket)==RF_MEDIA_PENDING && ticket);
  for (int tries=0;tries<500;++tries) {
    RFMediaOutcome out={0};
    if (rf_media_worker_take(w,&out)==RF_MEDIA_OK) {
      assert(out.ticket==ticket && out.result==RF_MEDIA_OK);
      return;
    }
    SDL_Delay(10);
  }
  assert(!"missing command outcome");
}

static void copy_state(RFMediaWorker *w,uint64_t size)
{
  for (int tries=0;tries<500;++tries) {
    if (rf_media_worker_status(w).usage.committed==size) return;
    SDL_Delay(10);
  }
  assert(!"unexpected device usage");
}

static void wait_current(RFMediaWorker *w)
{
  for (int n=0;n<500 && rf_media_worker_status(w).connection!=RF_MEDIA_CURRENT;++n) SDL_Delay(10);
  assert(rf_media_worker_status(w).connection==RF_MEDIA_CURRENT);
}

// @relation(RF-SWT-MEDIA-HELM-006, scope=range_start, role=Test)
static void link_resolution(RFMediaWorker *w)
{
  RFRoute route={.kind=LINK_REC_VIDEO,.id={"rec","ytv_fixture"}};
  rf_media_worker_link(w,1,&route);
  for (int n=0;n<500 && rf_media_worker_link_result(w,1)==RF_MEDIA_PENDING;++n) SDL_Delay(10);
  assert(rf_media_worker_link_result(w,1)==RF_MEDIA_OK);
  SDL_AtomicSet(&revoked,1);
  rf_media_worker_foreground(w,1);
  for (int n=0;n<500 && rf_media_worker_status(w).error!=RF_MEDIA_DENIED;++n) SDL_Delay(10);
  assert(rf_media_worker_status(w).error==RF_MEDIA_DENIED);
  rf_media_worker_link(w,2,&route);
  for (int n=0;n<500 && rf_media_worker_link_result(w,2)==RF_MEDIA_PENDING;++n) SDL_Delay(10);
  assert(rf_media_worker_link_result(w,1)==RF_MEDIA_STALE);
  assert(rf_media_worker_link_result(w,2)==RF_MEDIA_DENIED);
  assert(!SDL_AtomicGet(&pulls));
  SDL_AtomicSet(&revoked,0);
  rf_media_worker_foreground(w,1);
  wait_current(w);
}
// @relation(RF-SWT-MEDIA-HELM-006, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-029, RF-SWT-MEDIA-HELM-030, scope=range_start, role=Test)
static void offline_replay(RFNocProfile *p)
{
  SDL_AtomicSet(&writes,1); SDL_AtomicSet(&online,1);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,"view-fixture")==RF_MEDIA_OK);
  wait_current(w);
  rf_media_worker_foreground(w,0);
  RFMediaObservation o={.kind=RF_MEDIA_OBS_PLAYED,.item=video,.play_id=1,.sequence=1,.basis="0:7",
      .position_ms=0,.duration_ms=600000};
  assert(rf_media_worker_observe(w,&o)==RF_MEDIA_PENDING);
  o.kind=RF_MEDIA_OBS_PAUSE; o.sequence=2; o.position_ms=90000;
  assert(rf_media_worker_observe(w,&o)==RF_MEDIA_PENDING);
  o.kind=RF_MEDIA_OBS_COMPLETE; o.sequence=3; o.position_ms=600000;
  assert(rf_media_worker_observe(w,&o)==RF_MEDIA_PENDING);
  assert(!SDL_AtomicGet(&starts));
  rf_media_worker_foreground(w,1);
  for (int n=0;n<500 && !SDL_AtomicGet(&starts);++n) SDL_Delay(10);
  assert(SDL_AtomicGet(&starts)==1);
  close_worker(w);
  assert(rf_media_worker_open(&w,p,"view-fixture")==RF_MEDIA_OK);
  wait_current(w);
  for (int n=0;n<500 && !SDL_AtomicGet(&progress);++n) SDL_Delay(10);
  assert(SDL_AtomicGet(&starts)==2 && SDL_AtomicGet(&progress)==1);
  post(w,(RFMediaRequest){.action=RF_MEDIA_HISTORY_CLEAR});
  for (int n=0;n<500 && !SDL_AtomicGet(&clears);++n) SDL_Delay(10);
  assert(SDL_AtomicGet(&clears)==1);
  close_worker(w);
}
// @relation(RF-SWT-MEDIA-HELM-029, RF-SWT-MEDIA-HELM-030, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-009, scope=range_start, role=Test)
static void reuse_processing_acquisition(RFNocProfile *p)
{
  SDL_AtomicSet(&writes,1); SDL_AtomicSet(&online,1); SDL_AtomicSet(&acquiring,1);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,"processing-fixture")==RF_MEDIA_OK);
  wait_current(w);
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  RFStore db={0}; RFMediaStore *store=NULL;
  assert(rf_store_open(&db,p->db)==SQLITE_OK);
  assert(rf_media_store_open(&store,&db,NULL)==RF_MEDIA_OK);
  RFMediaQuery query={.table=RF_MEDIA_DEVICE_JOBS};
  RFMediaRow row={0}; RFMediaCursor next={0}; size_t count=0;
  assert(rf_media_store_page(store,&query,NULL,&row,1,&count,&next)==RF_MEDIA_OK);
  assert(count==1 && row.state==RF_MEDIA_JOB_PROCESSING && !strcmp(row.job.id,"rcj_fixture"));
  assert(SDL_AtomicGet(&pulls)==1);
  SDL_AtomicSet(&acquiring,0);
  rf_media_worker_foreground(w,1);
  copy_state(w,3);
  assert(SDL_AtomicGet(&pulls)==2);
  close_worker(w);
  rf_media_store_close(store); rf_store_close(&db);
}
// @relation(RF-SWT-MEDIA-HELM-009, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-010, scope=range_start, role=Test)
static void resumed_range(RFNocProfile *p)
{
  SDL_AtomicSet(&resume_fixture,1); SDL_AtomicSet(&online,1);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,"resume-fixture")==RF_MEDIA_OK);
  wait_current(w);
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  for (int n=0;n<500 && rf_media_worker_status(w).usage.partial!=RF_MEDIA_CHUNK_MAX;++n) SDL_Delay(10);
  assert(rf_media_worker_status(w).usage.partial==RF_MEDIA_CHUNK_MAX);
  close_worker(w);
  assert(rf_media_worker_open(&w,p,"resume-fixture")==RF_MEDIA_OK);
  for (int n=0;n<500 && rf_media_worker_status(w).usage.partial!=RF_MEDIA_CHUNK_MAX;++n) SDL_Delay(10);
  assert(rf_media_worker_status(w).usage.partial==RF_MEDIA_CHUNK_MAX);
  assert(!SDL_AtomicGet(&tail_slices));
  SDL_AtomicSet(&bad_etag,1); SDL_AtomicSet(&online,1);
  rf_media_worker_foreground(w,1);
  for (int n=0;n<500 && rf_media_worker_status(w).error!=RF_MEDIA_CORRUPT;++n) SDL_Delay(10);
  assert(rf_media_worker_status(w).error==RF_MEDIA_CORRUPT);
  assert(rf_media_worker_status(w).usage.partial==RF_MEDIA_CHUNK_MAX && !rf_media_worker_status(w).usage.committed);
  RFStore db={0}; RFMediaStore *store=NULL;
  assert(rf_store_open(&db,p->db)==SQLITE_OK);
  assert(rf_media_store_open(&store,&db,NULL)==RF_MEDIA_OK);
  RFMediaQuery q={.table=RF_MEDIA_DEVICE_JOBS};
  RFMediaRow row={0}; RFMediaCursor cursor={0}; size_t count=0;
  assert(rf_media_store_page(store,&q,NULL,&row,1,&count,&cursor)==RF_MEDIA_OK && count==1);
  assert(row.state==RF_MEDIA_JOB_FAILED && SDL_AtomicGet(&tail_slices)==1);
  SDL_AtomicSet(&bad_etag,0);
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_RETRY,.key=row.key});
  copy_state(w,RF_MEDIA_CHUNK_MAX+3);
  assert(SDL_AtomicGet(&first_slice)==1 && SDL_AtomicGet(&tail_slices)==2);
  RFMediaCopy full=copy; full.bytes=RF_MEDIA_CHUNK_MAX+3;
  RFMediaLease lease={0};
  assert(rf_media_lease_acquire("resume-fixture",&full,&lease)==RF_MEDIA_OK);
  FILE *file=fopen(lease.path,"rb"); assert(file);
  for (unsigned i=0;i<RF_MEDIA_CHUNK_MAX;++i) assert(fgetc(file)=='x');
  assert(fgetc(file)=='a' && fgetc(file)=='b' && fgetc(file)=='c' && fgetc(file)==EOF);
  fclose(file); rf_media_lease_release(&lease);
  rf_media_store_close(store); rf_store_close(&db);
  close_worker(w);
}
static void cancelled_range(RFNocProfile *p)
{
  SDL_AtomicSet(&first_slice,0); SDL_AtomicSet(&tail_slices,0); SDL_AtomicSet(&online,1);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,"cancel-fixture")==RF_MEDIA_OK);
  wait_current(w);
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  for (int n=0;n<500 && rf_media_worker_status(w).usage.partial!=RF_MEDIA_CHUNK_MAX;++n) SDL_Delay(10);
  assert(rf_media_worker_status(w).usage.partial==RF_MEDIA_CHUNK_MAX);
  RFStore db={0}; RFMediaStore *store=NULL;
  assert(rf_store_open(&db,p->db)==SQLITE_OK);
  assert(rf_media_store_open(&store,&db,NULL)==RF_MEDIA_OK);
  RFMediaQuery q={.table=RF_MEDIA_DEVICE_JOBS};
  RFMediaRow row={0}; RFMediaCursor cursor={0}; size_t count=0;
  assert(rf_media_store_page(store,&q,NULL,&row,1,&count,&cursor)==RF_MEDIA_OK && count==1);
  RFMediaKey job=row.key;
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_CANCEL,.key=job});
  assert(!rf_media_worker_status(w).usage.partial);
  close_worker(w);
  SDL_AtomicSet(&online,1);
  assert(rf_media_worker_open(&w,p,"cancel-fixture")==RF_MEDIA_OK);
  wait_current(w);
  assert(rf_media_store_get(store,RF_MEDIA_DEVICE_JOBS,&job,&row)==RF_MEDIA_OK && row.state==RF_MEDIA_JOB_CANCELLED);
  assert(!SDL_AtomicGet(&tail_slices) && !rf_media_worker_status(w).usage.committed && !rf_media_worker_status(w).usage.partial);
  close_worker(w);
  rf_media_store_close(store); rf_store_close(&db);
}
// @relation(RF-SWT-MEDIA-HELM-010, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-007, RF-SWT-MEDIA-HELM-008, RF-SWT-MEDIA-HELM-009, RF-SWT-MEDIA-HELM-013, scope=range_start, role=Test)
int main(int argc,char **argv)
{
  assert(argc==3);
  RFNocProfile p={.writable=1};
  assert(strlen(argv[1])<sizeof p.db && strlen(argv[2])<sizeof p.db);
  strcpy(p.db,argv[1]);
  RFMediaWorker *w=NULL;
  SDL_AtomicSet(&online,1);
  assert(rf_media_worker_open(&w,&p,"fixture")==RF_MEDIA_OK);
  wait_current(w);
  link_resolution(w);
  assert(!SDL_AtomicGet(&pulls));
  RFMediaObservation obs={.kind=RF_MEDIA_OBS_PLAYED,.item=video,.play_id=1,.sequence=1,.basis="0:7",
      .position_ms=0,.duration_ms=600000};
  assert(rf_media_worker_observe(w,&obs)==RF_MEDIA_DENIED);
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  copy_state(w,3);
  assert(SDL_AtomicGet(&pulls)==1);
  close_worker(w);

  SDL_AtomicSet(&online,0);
  strcpy(p.db,argv[2]); /* Cache was deleted; device journal and bytes survived. */
  assert(rf_media_worker_open(&w,&p,"fixture")==RF_MEDIA_OK);
  copy_state(w,3);
  RFStore db={0}; RFMediaStore *store=NULL; RFMediaRow row={0};
  assert(rf_store_open(&db,p.db)==SQLITE_OK);
  assert(rf_media_store_open(&store,&db,NULL)==RF_MEDIA_OK);
  assert(rf_media_store_get(store,RF_MEDIA_DEVICE_COPIES,&video,&row)==RF_MEDIA_OK);
  assert(row.device_playable && rf_media_wire_copy_equal(&row.entry.copy,&copy));
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_REMOVE,.key=video,.copy=copy});
  copy_state(w,0);
  assert(rf_media_store_get(store,RF_MEDIA_DEVICE_COPIES,&video,&row)==RF_MEDIA_MISSING);
  assert(SDL_AtomicGet(&pulls)==1);
  rf_media_store_close(store); rf_store_close(&db);
  close_worker(w);
  offline_replay(&p);
  reuse_processing_acquisition(&p);
  resumed_range(&p);
  cancelled_range(&p);
}
// @relation(RF-SWT-MEDIA-HELM-007, RF-SWT-MEDIA-HELM-008, RF-SWT-MEDIA-HELM-009, RF-SWT-MEDIA-HELM-013, scope=range_end)
