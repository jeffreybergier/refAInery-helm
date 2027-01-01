#include "media_worker.h"
#include "media_wire.h"
#include "media_storage.h"
#include "media_lane.h"
#include "bunk_auth.inc"
#include <SDL.h>
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>

static SDL_atomic_t online, catalog_requests, pulls, starts, progress, clears, revoked, acquiring;
static SDL_atomic_t resume_fixture, first_slice, bad_etag, tail_slices;
static char original_start[4097];
static SDL_atomic_t replay_case, remote_version, remote_epoch, remote_events, rejected;
static SDL_atomic_t reject_acquisition, many_ranges, stat_calls, block_discard;
enum { RANGE_COUNT=5 };
RFMediaResult __real_rf_media_disk_stat(RFMediaDisk *,const RFMediaCopy *,RFMediaFileState *);
RFMediaResult __wrap_rf_media_disk_stat(RFMediaDisk *disk,const RFMediaCopy *file,RFMediaFileState *state)
{
  if (SDL_AtomicGet(&many_ranges)) SDL_AtomicAdd(&stat_calls,1);
  return __real_rf_media_disk_stat(disk,file,state);
}
RFMediaResult __real_rf_media_disk_discard(RFMediaDisk *,const RFMediaCopy *);
RFMediaResult __wrap_rf_media_disk_discard(RFMediaDisk *disk,const RFMediaCopy *file)
{
  return SDL_AtomicGet(&block_discard) ? RF_MEDIA_IO : __real_rf_media_disk_discard(disk,file);
}
static const char absent_snapshot[]="{\"cursor\":null,\"next\":null,\"rows\":["
  "{\"type\":\"status\",\"kind\":\"sync\",\"state\":\"current\",\"lastAttemptAt\":null,\"lastSuccessAt\":null,"
  "\"nextEligibleAt\":null,\"failure\":null,\"historyEpoch\":7,\"completeBytes\":0,\"incompleteBytes\":0},"
  "{\"type\":\"video\",\"id\":\"ytv_fixture\",\"title\":null,\"channel\":null,\"durationMs\":null,"
  "\"publishedAt\":null,\"artworkId\":null,\"availability\":\"unknown\",\"file\":null,"
  "\"view\":{\"version\":0,\"viewed\":false,\"completed\":false,\"positionMs\":null}},"
  "{\"type\":\"video\",\"id\":\"ytv_private\",\"title\":null,\"channel\":null,\"durationMs\":null,"
  "\"publishedAt\":null,\"artworkId\":null,\"availability\":\"private\",\"file\":null,"
  "\"view\":{\"version\":0,\"viewed\":false,\"completed\":false,\"positionMs\":null}}]}";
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

static SDL_atomic_t art_catalog, art_requests;
static SDL_atomic_t retry_count;
static const char pending_snapshot[]="{\"cursor\":null,\"next\":null,\"rows\":["
  "{\"type\":\"status\",\"kind\":\"sync\",\"state\":\"current\",\"lastAttemptAt\":null,\"lastSuccessAt\":null,"
  "\"nextEligibleAt\":null,\"failure\":null,\"historyEpoch\":7,\"completeBytes\":0,\"incompleteBytes\":0},"
  "{\"type\":\"status\",\"kind\":\"job\",\"id\":\"rcj_fixture\",\"videoId\":\"ytv_fixture\",\"state\":\"processing\","
  "\"bytes\":3,\"total\":3,\"etaSeconds\":0,\"failure\":null,\"updatedAt\":\"2026-01-01T00:00:00.000Z\"},"
  "{\"type\":\"video\",\"id\":\"ytv_fixture\",\"title\":null,\"channel\":null,\"durationMs\":null,"
  "\"publishedAt\":null,\"artworkId\":null,\"availability\":\"available\",\"file\":null,"
  "\"view\":{\"version\":0,\"viewed\":false,\"completed\":false,\"positionMs\":null}}]}";

int rf_noc_request(const RFNoc *n,const char *path,const char *json,RFResponse *r)
{
  (void)n;
  assert(!json);
  SDL_AtomicAdd(&catalog_requests,1);
  if (!SDL_AtomicGet(&online)) return 0;
  assert(!strcmp(path,"/api/rec/catalog"));
  if (SDL_AtomicGet(&revoked)) { r->status=401; observe_status(r->status); return 1; }
  const char *body=SDL_AtomicGet(&reject_acquisition) ? absent_snapshot : SDL_AtomicGet(&acquiring) ? pending_snapshot : snapshot;
  char failed[sizeof pending_snapshot+32];
  if (SDL_AtomicGet(&acquiring)==2) {
    const char *state=strstr(pending_snapshot,"\"processing\"");
    const char *tail=strstr(state,"\"updatedAt\"");
    snprintf(failed,sizeof failed,"%.*s\"failed\",\"bytes\":0,\"total\":3,\"etaSeconds\":null,\"failure\":\"no_space\",%s",
      (int)(state-pending_snapshot),pending_snapshot,tail);
    body=failed;
  }
  char illustrated[sizeof snapshot+512];
  if (SDL_AtomicGet(&art_catalog)) {
    const char *v=strstr(snapshot,"{\"type\":\"video\""), *id=strstr(v,"\"artworkId\":null")+12;
    snprintf(illustrated,sizeof illustrated,"%.*s"
      "{\"type\":\"playlist\",\"id\":\"ytp_a\",\"kind\":\"playlist\",\"title\":null,\"artworkId\":\"rca_cover\","
      "\"entryCount\":0,\"downloadedCount\":0,\"syncState\":\"current\"},"
      "{\"type\":\"playlist\",\"id\":\"ytp_b\",\"kind\":\"playlist\",\"title\":null,\"artworkId\":\"rca_cover\","
      "\"entryCount\":0,\"downloadedCount\":0,\"syncState\":\"current\"},%.*s\"rca_fixture\"%s",
      (int)(v-snapshot),snapshot,(int)(id-v),v,id+4);
    body=illustrated;
  }
  char large[sizeof snapshot+20];
  if (body==snapshot && (SDL_AtomicGet(&resume_fixture) || SDL_AtomicGet(&many_ranges))) {
    const char *field=strstr(body,"\"total\":3");
    assert(field);
    unsigned total=SDL_AtomicGet(&many_ranges) ? RANGE_COUNT*RF_MEDIA_CHUNK_MAX : RF_MEDIA_CHUNK_MAX+3;
    snprintf(large,sizeof large,"%.*s\"total\":%u%s",(int)(field-body),body,total,field+9);
    body=large;
  }
  r->status=200; r->length=strlen(body); r->data=malloc(r->length+1);
  assert(r->data); memcpy(r->data,body,r->length+1);
  return 1;
}
int rf_noc_request_kind(const RFNoc *n,const char *p,const char *k,const char *j,RFResponse *r)
{
  (void)n;
  assert(!SDL_AtomicGet(&revoked) && SDL_AtomicGet(&online));
  assert(!strcmp(p,"/api/rec/control") && !strcmp(k,"rec-control"));
  cJSON *root=cJSON_Parse(j);
  assert(root);
  const char *action=cJSON_GetObjectItemCaseSensitive(root,"action")->valuestring;
  const char *op=cJSON_GetObjectItemCaseSensitive(root,"operationId")->valuestring;
  char body[512];
  if (SDL_AtomicGet(&reject_acquisition)) {
    assert(!strcmp(action,"download"));
    r->status=409;
    cJSON_Delete(root);
    return 1;
  }
  int scenario=SDL_AtomicGet(&replay_case);
  if (SDL_AtomicGet(&acquiring)==2) {
    assert(!strcmp(action,"retry") && !strcmp(cJSON_GetObjectItemCaseSensitive(root,"id")->valuestring,"rcj_fixture"));
    SDL_AtomicAdd(&retry_count,1);
    SDL_AtomicSet(&acquiring,0);
    snprintf(body,sizeof body,"{\"operationId\":\"%s\",\"action\":\"retry\",\"id\":\"rcj_fixture\",\"outcome\":\"accepted\","
        "\"jobId\":\"rcj_fixture\",\"viewVersion\":null,\"historyEpoch\":null}",op);
  } else if (scenario) {
    assert(!strcmp(action,"view"));
    int base=cJSON_GetObjectItemCaseSensitive(root,"baseVersion")->valueint;
    int epoch=cJSON_GetObjectItemCaseSensitive(root,"historyEpoch")->valueint;
    int version=SDL_AtomicGet(&remote_version);
    if (base!=version || epoch!=SDL_AtomicGet(&remote_epoch)) {
      /* The retry advances from its own ACK and never adopts the peer guard. */
      if (scenario!=1) assert(base==2 && epoch==7);
      SDL_AtomicAdd(&rejected,1);
      r->status=409;
      cJSON_Delete(root);
      return 1;
    }
    int n=SDL_AtomicAdd(&remote_events,1);
    const char *kind=cJSON_GetObjectItemCaseSensitive(root,"event")->valuestring;
    assert(!strcmp(kind,n%2 ? "progress" : "start"));
    SDL_AtomicSet(&remote_version,version+1);
    /* A peer rewinds after the first play, or clears its history epoch. */
    if (n==1 && scenario==2) SDL_AtomicAdd(&remote_version,1);
    if (n==1 && scenario==3) SDL_AtomicAdd(&remote_epoch,1);
    snprintf(body,sizeof body,"{\"operationId\":\"%s\",\"action\":\"view\",\"id\":\"ytv_fixture\",\"outcome\":\"accepted\","
        "\"jobId\":null,\"viewVersion\":%d,\"historyEpoch\":%d}",op,version+1,epoch);
  } else if (!strcmp(action,"clear")) {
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
      SDL_AtomicSet(&online,0); /* hold reconnect until the new worker; don't race the poll timer */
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
  if (!strncmp(path,"/api/rec/artwork?",17)) {
    static const unsigned char png[]={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,156,99,144,179,137,250,15,0,2,228,1,180,30,120,21,150,0,0,0,0,73,69,78,68,174,66,96,130};
    assert(!range && !tag && cap>=sizeof png);
    SDL_AtomicAdd(&art_requests,1);
    assert(SDL_AtomicGet(&online));
    assert(!strcmp(path,"/api/rec/artwork?id=rca_cover") || !strcmp(path,"/api/rec/artwork?id=rca_fixture") || !strcmp(path,"/api/rec/artwork?id=rca_malformed"));
    if (SDL_AtomicGet(&revoked) || (SDL_AtomicGet(&art_catalog)==2 && strstr(path,"rca_cover"))) {
      out->status=403; return 1;
    }
    *out=(RFNocMediaResponse){.status=200,.length=sizeof png,.content_type="image/png"};
    snprintf(out->content_length,sizeof out->content_length,"%zu",sizeof png);
    memcpy(body,png,sizeof png);
    if (!strcmp(path,"/api/rec/artwork?id=rca_malformed")) body[0]=0;
    return 1;
  }
  assert(!strcmp(path,"/api/rec/file?id=rcf_fixture&revision=rv_fixture"));
  assert(!strcmp(tag,"\"rv_fixture\"") && cap>=3);
  if (cancel(context) || !SDL_AtomicGet(&online)) return 0;
  if (SDL_AtomicGet(&many_ranges)) {
    unsigned start=(unsigned)SDL_AtomicAdd(&tail_slices,1)*RF_MEDIA_CHUNK_MAX;
    char expected[64];
    snprintf(expected,sizeof expected,"bytes=%u-%u",start,start+RF_MEDIA_CHUNK_MAX-1);
    assert(cap==RF_MEDIA_CHUNK_MAX && start<RANGE_COUNT*RF_MEDIA_CHUNK_MAX && !strcmp(range,expected));
    memset(body,'x',cap);
    *out=(RFNocMediaResponse){.status=206,.length=cap,.etag="\"rv_fixture\"",.content_type="video/mp4",
       .content_length="262144"};
    snprintf(out->content_range,sizeof out->content_range,"bytes %u-%u/%u",start,start+RF_MEDIA_CHUNK_MAX-1,
      RANGE_COUNT*RF_MEDIA_CHUNK_MAX);
    return 1;
  }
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

// @relation(RF-SWT-MEDIA-HELM-003, scope=range_start, role=Test)
static void fetch_artwork(RFMediaWorker *w,const char *id,RFMediaResult expected)
{
  RFMediaKey key={.scope="rec"}, returned={0};
  strcpy(key.id,id);
  assert(rf_media_worker_artwork(w,&key)==RF_MEDIA_PENDING);
  unsigned char *pixels=NULL;
  int width=0,height=0;
  RFMediaResult result=RF_MEDIA_EMPTY;
  for (int i=0;i<500;++i) {
    if (rf_media_worker_artwork_take(w,&returned,&pixels,&width,&height,&result)==RF_MEDIA_OK) break;
    SDL_Delay(10);
  }
  assert(!strcmp(returned.id,id) && result==expected);
  if (result==RF_MEDIA_OK) {
    assert(width==1 && height==1 && pixels && !memcmp(pixels,(unsigned char[]){30,60,90,255},4));
  } else assert(!pixels && !width && !height);
  free(pixels);
}
// @relation(RF-SWT-MEDIA-HELM-003, scope=range_end)

static void close_worker(RFMediaWorker *w)
{
  rf_media_worker_stop(w);
  for (int tries=0;tries<500;++tries) {
    if (rf_media_worker_close(w)==RF_MEDIA_OK) return;
    SDL_Delay(10);
  }
  assert(!"worker did not close");
}

static RFMediaResult post_result(RFMediaWorker *w,RFMediaRequest request)
{
  uint64_t ticket=0;
  assert(rf_media_worker_post(w,&request,&ticket)==RF_MEDIA_PENDING && ticket);
  for (int tries=0;tries<500;++tries) {
    RFMediaOutcome out={0};
    if (rf_media_worker_take(w,&out)==RF_MEDIA_OK) {
      assert(out.ticket==ticket);
      return out.result;
    }
    SDL_Delay(10);
  }
  assert(!"missing command outcome");
  return RF_MEDIA_BUSY;
}

static void post(RFMediaWorker *w,RFMediaRequest request)
{
  assert(post_result(w,request)==RF_MEDIA_OK);
}

static void copy_state_for(RFMediaWorker *w,uint64_t size,int polls)
{
  for (int tries=0;tries<polls;++tries) {
    if (rf_media_worker_status(w).usage.committed==size) return;
    SDL_Delay(10);
  }
  assert(!"unexpected device usage");
}

static void copy_state(RFMediaWorker *w,uint64_t size)
{ copy_state_for(w,size,500); }

static void wait_current_for(RFMediaWorker *w,int polls)
{
  for (int n=0;n<polls && rf_media_worker_status(w).connection!=RF_MEDIA_CURRENT;++n) SDL_Delay(10);
  assert(rf_media_worker_status(w).connection==RF_MEDIA_CURRENT);
}

static void wait_current(RFMediaWorker *w)
{ wait_current_for(w,500); }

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
  SDL_AtomicSet(&online,1);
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
  SDL_AtomicSet(&online,1);
  assert(rf_media_worker_open(&w,p,"view-fixture")==RF_MEDIA_OK);
  wait_current(w);
  for (int n=0;n<500 && !SDL_AtomicGet(&progress);++n) SDL_Delay(10);
  assert(SDL_AtomicGet(&starts)==2 && SDL_AtomicGet(&progress)==1);
  post(w,(RFMediaRequest){.action=RF_MEDIA_HISTORY_CLEAR,.basis="0:7"});
  for (int n=0;n<500 && !SDL_AtomicGet(&clears);++n) SDL_Delay(10);
  assert(SDL_AtomicGet(&clears)==1);
  close_worker(w);
}
// @relation(RF-SWT-MEDIA-HELM-029, RF-SWT-MEDIA-HELM-030, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-009, scope=range_start, role=Test)
static void reuse_processing_acquisition(RFNocProfile *p)
{
  /* Joining already authorized work is local intent, not a REC write. */
  SDL_AtomicSet(&online,1); SDL_AtomicSet(&acquiring,1);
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
  assert(count==1 && row.state==RF_MEDIA_JOB_QUEUED &&
    row.acquisition==RF_MEDIA_JOB_PROCESSING && !strcmp(row.job.id,"rcj_fixture"));
  RFMediaRow rec={0};
  assert(rf_media_store_get(store,RF_MEDIA_REC_JOBS,&row.job,&rec)==RF_MEDIA_OK);
  assert(rec.eta_seconds==0 && rec.total_known && rec.state==RF_MEDIA_JOB_PROCESSING);
  assert(SDL_AtomicGet(&pulls)==1);
  SDL_AtomicSet(&acquiring,2);
  rf_media_worker_foreground(w,1);
  for (int n=0;n<500 && row.state!=RF_MEDIA_JOB_FAILED;n++) {
    SDL_Delay(10);
    (void)rf_media_store_item_job(store,RF_MEDIA_DEVICE_JOBS,&video,0,&row);
  }
  assert(row.state==RF_MEDIA_JOB_FAILED && row.error==RF_MEDIA_SPACE);
  RFMediaRequest retry={.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video,.retry_rec="rcj_wrong"};
  strcpy(retry.replace_device,row.key.id);
  assert(post_result(w,retry)==RF_MEDIA_STALE);
  assert(rf_media_store_item_job(store,RF_MEDIA_DEVICE_JOBS,&video,0,&row)==RF_MEDIA_OK && row.state==RF_MEDIA_JOB_FAILED);
  strcpy(retry.retry_rec,"rcj_fixture");
  post(w,retry);
  copy_state(w,3);
  assert(SDL_AtomicGet(&retry_count)==1);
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
  SDL_AtomicSet(&block_discard,1);
  assert(post_result(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_CANCEL,.key=job})==RF_MEDIA_IO);
  assert(rf_media_worker_status(w).usage.partial==RF_MEDIA_CHUNK_MAX);
  close_worker(w); /* cancelled but not yet cleaned: restart must retry cleanup, not transfer */
  SDL_AtomicSet(&block_discard,0);
  SDL_AtomicSet(&online,1);
  assert(rf_media_worker_open(&w,p,"cancel-fixture")==RF_MEDIA_OK);
  wait_current(w);
  assert(rf_media_store_get(store,RF_MEDIA_DEVICE_JOBS,&job,&row)==RF_MEDIA_MISSING); /* settled tombstone */
  assert(!SDL_AtomicGet(&tail_slices) && !rf_media_worker_status(w).usage.committed && !rf_media_worker_status(w).usage.partial);
  close_worker(w);
  rf_media_store_close(store); rf_store_close(&db);
}

static void range_offset_hot_path(RFNocProfile *p)
{
  SDL_AtomicSet(&resume_fixture,0); SDL_AtomicSet(&many_ranges,1);
  SDL_AtomicSet(&tail_slices,0); SDL_AtomicSet(&stat_calls,0); SDL_AtomicSet(&online,1);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,"range-count")==RF_MEDIA_OK);
  wait_current(w);
#ifdef RF_UNRESTRICTED_DOWNLOADS
  /* The worker must fetch and commit every range without foregrounding. */
  rf_media_worker_foreground(w,0);
#endif
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  copy_state(w,RANGE_COUNT*RF_MEDIA_CHUNK_MAX);
  close_worker(w);
  assert(SDL_AtomicGet(&tail_slices)==RANGE_COUNT);
  assert(SDL_AtomicGet(&stat_calls)==1); /* one recovery check, not one prefix verification per range */
  SDL_AtomicSet(&many_ranges,0);
}
// @relation(RF-SWT-MEDIA-HELM-010, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-021, scope=range_start, role=Test)
static void corrupt_copy_reconciliation(RFNocProfile *p)
{
  SDL_AtomicSet(&resume_fixture,0);
  SDL_AtomicSet(&online,1);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,"corrupt-fixture")==RF_MEDIA_OK);
  wait_current(w);
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  copy_state(w,3);
  RFMediaLease lease={0};
  assert(rf_media_lease_acquire("corrupt-fixture",&copy,&lease)==RF_MEDIA_OK);
  assert(truncate(lease.path,1)==0);
  rf_media_lease_release(&lease);
  rf_media_worker_foreground(w,1);
  for (int i=0;i<500 && !rf_media_worker_status(w).device_ready;++i) SDL_Delay(10);
  assert(rf_media_worker_status(w).device_ready); /* one bad file must not gate the whole index */
  RFStore db={0};
  RFMediaStore *store=NULL;
  RFMediaRow row;
  assert(rf_store_open(&db,p->db)==SQLITE_OK);
  assert(rf_media_store_open(&store,&db,NULL)==RF_MEDIA_OK);
  assert(rf_media_store_get(store,RF_MEDIA_DEVICE_COPIES,&video,&row)==RF_MEDIA_MISSING);
  assert(rf_media_store_item_job(store,RF_MEDIA_DEVICE_JOBS,&video,0,&row)==RF_MEDIA_OK);
  assert(row.state==RF_MEDIA_JOB_FAILED && row.error==RF_MEDIA_CORRUPT);
  assert(!(row.actions&RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_RETRY)));
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_CANCEL,.key=row.key});
  rf_media_store_close(store); rf_store_close(&db);
  close_worker(w);
  assert(rf_media_lease_acquire("corrupt-fixture",&copy,&lease)==RF_MEDIA_MISSING);
}
// @relation(RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-021, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-029, scope=range_start, role=Test)
static void repeated_offline_plays(RFNocProfile *p,int scenario)
{
  char ns[32];
  snprintf(ns,sizeof ns,"repeat-%d",scenario);
  SDL_AtomicSet(&replay_case,scenario);
  SDL_AtomicSet(&online,1);
  SDL_AtomicSet(&remote_version,0); SDL_AtomicSet(&remote_epoch,7);
  SDL_AtomicSet(&remote_events,0); SDL_AtomicSet(&rejected,0);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,ns)==RF_MEDIA_OK);
  wait_current(w);
  rf_media_worker_foreground(w,0);
  for (uint64_t play=1;play<=2;++play) {
    RFMediaObservation o={.kind=RF_MEDIA_OBS_PLAYED,.item=video,.play_id=play,.sequence=1,.basis="0:7",
        .position_ms=0,.duration_ms=600000};
    assert(rf_media_worker_observe(w,&o)==RF_MEDIA_PENDING);
    o.kind=RF_MEDIA_OBS_PAUSE; o.sequence=2; o.position_ms=90000*(int64_t)play;
    assert(rf_media_worker_observe(w,&o)==RF_MEDIA_PENDING);
  }
  close_worker(w); /* dependencies must survive restart, not just the in-memory play table */
  assert(!SDL_AtomicGet(&remote_events));
  assert(rf_media_worker_open(&w,p,ns)==RF_MEDIA_OK);
  for (int n=0;n<500 && SDL_AtomicGet(&remote_events)<4 && !SDL_AtomicGet(&rejected);++n) SDL_Delay(10);
  close_worker(w);
  assert(SDL_AtomicGet(&remote_events)==(scenario==1 ? 4 : 2));
  assert(SDL_AtomicGet(&rejected)==(scenario==1 ? 0 : 1));
  if (scenario!=1) {
    /* Restart discards the rejected replay's progress, but permits a genuinely
     * new play from a fresh guard without reviving the stale chain. */
    assert(rf_media_worker_open(&w,p,ns)==RF_MEDIA_OK);
    wait_current(w);
    RFMediaObservation fresh={.kind=RF_MEDIA_OBS_PLAYED,.item=video,.play_id=3,.sequence=1,
      .position_ms=0,.duration_ms=600000};
    snprintf(fresh.basis,sizeof fresh.basis,"%d:%d",SDL_AtomicGet(&remote_version),SDL_AtomicGet(&remote_epoch));
    assert(rf_media_worker_observe(w,&fresh)==RF_MEDIA_PENDING);
    for (int n=0;n<500 && SDL_AtomicGet(&remote_events)<3;++n) SDL_Delay(10);
    close_worker(w);
    assert(SDL_AtomicGet(&remote_events)==3 && SDL_AtomicGet(&rejected)==1);
  }
  SDL_AtomicSet(&replay_case,0);
}
// @relation(RF-SWT-MEDIA-HELM-029, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-011, scope=range_start, role=Test)
static void unaccepted_acquisition_can_be_cancelled(RFNocProfile *p)
{
  SDL_AtomicSet(&online,1); SDL_AtomicSet(&reject_acquisition,1);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,"rejected-acquire")==RF_MEDIA_OK);
  wait_current(w);
  RFStore db={0}; RFMediaStore *store=NULL;
  assert(rf_store_open(&db,p->db)==SQLITE_OK);
  assert(rf_media_store_open(&store,&db,NULL)==RF_MEDIA_OK);
  RFMediaRow row={0};
  const RFMediaKey hidden={"rec","ytv_private"};
  unsigned downloads=RF_MEDIA_ACTION_BIT(RF_MEDIA_ACQUIRE)|RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_DOWNLOAD);
  assert(rf_media_store_get(store,RF_MEDIA_ITEMS,&hidden,&row)==RF_MEDIA_OK && !(row.actions&downloads));
  assert(post_result(w,(RFMediaRequest){.action=RF_MEDIA_ACQUIRE,.key=hidden})==RF_MEDIA_STALE);
  assert(post_result(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=hidden})==RF_MEDIA_MISSING);
  assert(rf_media_store_get(store,RF_MEDIA_ITEMS,&video,&row)==RF_MEDIA_OK && row.source==RF_MEDIA_UNKNOWN);
  assert((row.actions&downloads)==downloads);
  post(w,(RFMediaRequest){.action=RF_MEDIA_ACQUIRE,.key=video});
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  for (int n=0;n<500;++n) {
    if (rf_media_store_item_job(store,RF_MEDIA_DEVICE_JOBS,&video,0,&row)==RF_MEDIA_OK &&
        row.state==RF_MEDIA_JOB_FAILED) break;
    SDL_Delay(10);
  }
  assert(row.state==RF_MEDIA_JOB_FAILED && !row.job.id[0] && !row.entry.copy.bytes);
  assert(row.actions==RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_CANCEL));
  assert(post_result(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_RETRY,.key=row.key})==RF_MEDIA_STALE);
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_CANCEL,.key=row.key});
  SDL_AtomicSet(&reject_acquisition,0);
  rf_media_worker_foreground(w,1);
  wait_current(w);
  /* Admission of a fresh intent is explicit, never a side effect of Retry. */
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  rf_media_store_close(store); rf_store_close(&db);
  close_worker(w);
}
// @relation(RF-SWT-MEDIA-HELM-011, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-012, RF-SWT-MEDIA-HELM-013, scope=range_start, role=Test)
static RFMediaResult count_intent(void *context,const RFMediaIntent *intent)
{
  assert(intent->request.action==RF_MEDIA_DEVICE_DOWNLOAD && intent->transfer==RF_MEDIA_JOB_COMPLETE);
  ++*(unsigned *)context;
  return RF_MEDIA_OK;
}

static void journal_capacity(RFNocProfile *p,int completed)
{
  const char *ns=completed ? "retained-limit" : "tombstone-limit";
  RFMediaDisk *disk=NULL; RFStore db={0}; RFMediaStore *store=NULL;
  assert(rf_media_disk_open(&disk,ns)==RF_MEDIA_OK && rf_store_open(&db,p->db)==SQLITE_OK);
  assert(rf_media_store_open(&store,&db,disk)==RF_MEDIA_OK);
  for (unsigned n=1;n<=RF_MEDIA_RECORD_LIMIT;++n) {
    RFMediaIntent i={.request={.action=RF_MEDIA_DEVICE_DOWNLOAD,.key={.scope="rec"}},
      .transfer=completed ? RF_MEDIA_JOB_COMPLETE : RF_MEDIA_JOB_CANCELLED};
    snprintf(i.id,sizeof i.id,"00000000-0000-4000-8000-%012u",n);
    snprintf(i.order,sizeof i.order,"%020u",n);
    snprintf(i.request.key.id,sizeof i.request.key.id,"ytv_retained_%u",n);
    if (completed) {
      i.source=copy; i.source.item=i.request.key; i.offset=i.source.bytes;
      assert(rf_media_disk_write(disk,&i.source,0,"abc",3)==RF_MEDIA_OK);
      assert(rf_media_disk_commit(disk,&i.source)==RF_MEDIA_OK);
    } else strcpy(i.receipt,"clean"); /* old successful cancellation records */
    assert(rf_media_store_intent_put(store,&i)==RF_MEDIA_OK);
  }
  rf_media_store_close(store); rf_store_close(&db); rf_media_disk_close(disk);
  SDL_AtomicSet(&online,1);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,ns)==RF_MEDIA_OK);
  /* Full-capacity startup reconciles thousands of durable files and SQLite
   * writes. Bound it separately from the small fixtures on real filesystems. */
  int polls=completed ? 4000 : 500;
  uint64_t expected_bytes=3*(completed ? RF_MEDIA_RECORD_LIMIT+1u : 1u);
  wait_current_for(w,polls);
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  copy_state_for(w,expected_bytes,polls);
  close_worker(w);
  /* The journal and committed copies both survive another worker startup. */
  assert(rf_media_worker_open(&w,p,ns)==RF_MEDIA_OK);
  copy_state_for(w,expected_bytes,polls);
  close_worker(w);
  assert(rf_media_disk_open(&disk,ns)==RF_MEDIA_OK && rf_store_open(&db,p->db)==SQLITE_OK);
  assert(rf_media_store_open(&store,&db,disk)==RF_MEDIA_OK);
  unsigned count=0;
  assert(rf_media_store_intents(store,count_intent,&count)==RF_MEDIA_OK);
  assert(count==(completed ? RF_MEDIA_RECORD_LIMIT+1u : 1u));
  rf_media_store_close(store); rf_store_close(&db); rf_media_disk_close(disk);
}
// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-012, RF-SWT-MEDIA-HELM-013, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-007, RF-SWT-MEDIA-HELM-008, RF-SWT-MEDIA-HELM-009, RF-SWT-MEDIA-HELM-013, scope=range_start, role=Test)
static void offline_access(RFNocProfile *p)
{
  static const struct { const char *cached; RFMediaAccess expected; } cases[]={
    {"",RF_ACCESS_UNCHECKED},{"read",RF_ACCESS_CONFIRMED},{"write",RF_ACCESS_CONFIRMED},
    {"ok",RF_ACCESS_CONFIRMED},{"invalid",RF_ACCESS_UNCHECKED},{"none",RF_ACCESS_REJECTED}
  };
  SDL_AtomicSet(&online,0);
  RFStore db={0};
  assert(rf_store_open(&db,p->db)==SQLITE_OK);
  for (size_t i=0;i<SDL_arraysize(cases);++i) {
    if (i) assert(rf_store_pref_set(&db,"media-auth-v1",cases[i].cached)==SQLITE_OK);
    RFMediaWorker *w=NULL;
    assert(rf_media_worker_open(&w,p,"access-fixture")==RF_MEDIA_OK);
    for (int n=0;n<500 && rf_media_worker_status(w).connection==RF_MEDIA_CONNECTING;++n) SDL_Delay(10);
    RFMediaWorkerStatus status=rf_media_worker_status(w);
    assert(status.connection==RF_MEDIA_STALE_REMOTE && status.device_ready && status.access==cases[i].expected);
    if (status.access!=RF_ACCESS_CONFIRMED) {
      uint64_t ticket=0;
      assert(rf_media_worker_post(w,&(RFMediaRequest){.action=RF_MEDIA_ACQUIRE,.key=video},&ticket)==RF_MEDIA_DENIED && !ticket);
    }
    close_worker(w);
    if (status.access==RF_ACCESS_CONFIRMED) {
      char value[8];
      assert(rf_store_pref_get(&db,"media-auth-v1",value,sizeof value)==SQLITE_OK && !strcmp(value,"ok"));
    }
  }
  rf_store_close(&db);
}

static void wait_startup_busy(RFMediaWorker *w)
{
  for (int n=0;n<300 && rf_media_worker_status(w).error==RF_MEDIA_OK;++n) SDL_Delay(10);
  RFMediaWorkerStatus blocked=rf_media_worker_status(w);
  assert(blocked.error==RF_MEDIA_BUSY && !blocked.catalog_ready && !blocked.device_ready);
}

static void startup_recovers_after_writer_releases(RFNocProfile *p)
{
  RFStore peer={0};
  assert(rf_store_open(&peer,p->db)==SQLITE_OK);
  /* A new media profile can have the core schema and a persisted denial,
   * but not yet have the media tables. No network responses are simulated. */
  assert(rf_store_pref_set(&peer,"media-auth-v1","none")==SQLITE_OK);
  assert(sqlite3_exec(peer.db,"BEGIN IMMEDIATE",NULL,NULL,NULL)==SQLITE_OK);
  RFMediaWorker *w=NULL;
  assert(rf_media_worker_open(&w,p,"startup-fixture")==RF_MEDIA_OK);
  wait_startup_busy(w);
  close_worker(w); /* Stop with schema still locked. */
  assert(rf_media_worker_open(&w,p,"startup-fixture")==RF_MEDIA_OK);
  wait_startup_busy(w);
  uint64_t ticket=0;
  assert(rf_media_worker_post(w,&(RFMediaRequest){.action=RF_MEDIA_ACQUIRE,.key=video},&ticket)==RF_MEDIA_DENIED && !ticket);
  assert(sqlite3_exec(peer.db,"COMMIT",NULL,NULL,NULL)==SQLITE_OK);
  for (int n=0;n<300 && !rf_media_worker_status(w).device_ready;++n) SDL_Delay(10);
  RFMediaWorkerStatus ready=rf_media_worker_status(w);
  assert(ready.catalog_ready && ready.device_ready && ready.access==RF_ACCESS_REJECTED);
  assert(rf_media_worker_post(w,&(RFMediaRequest){.action=RF_MEDIA_ACQUIRE,.key=video},&ticket)==RF_MEDIA_DENIED && !ticket);
  RFMediaStore *read=NULL;
  assert(rf_media_store_open(&read,&peer,NULL)==RF_MEDIA_OK);
  RFMediaRow row;
  assert(rf_media_store_get(read,RF_MEDIA_ITEMS,&video,&row)==RF_MEDIA_MISSING);
  rf_media_store_close(read);
  close_worker(w);

  /* With the legacy schema present, the same lock must not withhold cached
   * access. Even when optional DDL cannot run, the worker publishes readiness. */
  RFMediaDisk *disk=NULL;
  RFMediaStore *writer=NULL;
  assert(rf_media_disk_open(&disk,"startup-fixture")==RF_MEDIA_OK);
  assert(rf_media_worker_open(&w,p,"startup-fixture")==RF_MEDIA_OK);
  wait_startup_busy(w);
  rf_media_disk_close(disk);
  for (int n=0;n<300 && !rf_media_worker_status(w).device_ready;++n) SDL_Delay(10);
  assert(rf_media_worker_status(w).device_ready);
  close_worker(w);
  assert(rf_media_disk_open(&disk,"startup-fixture")==RF_MEDIA_OK);
  assert(rf_media_store_open(&writer,&peer,disk)==RF_MEDIA_OK);
  RFMediaRow stale={.key=video,.device_playable=1,.entry.copy=copy};
  RFMediaChange saved={RF_MEDIA_DEVICE_COPIES,stale.key,0,&stale};
  assert(rf_media_store_apply(writer,&saved,1,NULL)==RF_MEDIA_OK);
  rf_media_store_close(writer);
  rf_media_disk_close(disk);
  assert(sqlite3_exec(peer.db,"DROP INDEX IF EXISTS media_video_seek_v1;"
    "DROP INDEX IF EXISTS media_video_item_v1; DROP INDEX IF EXISTS media_playable_v1; BEGIN IMMEDIATE;",
    NULL,NULL,NULL)==SQLITE_OK);
  int requests=SDL_AtomicGet(&catalog_requests);
  assert(rf_media_worker_open(&w,p,"startup-fixture")==RF_MEDIA_OK);
  for (int n=0;n<300 && !rf_media_worker_status(w).catalog_ready;++n) SDL_Delay(10);
  ready=rf_media_worker_status(w);
  assert(ready.catalog_ready && ready.access==RF_ACCESS_REJECTED && !ready.device_ready);
  /* Let the worker reach its first catalog request with the lock still held;
   * the earlier index attempt must have yielded rather than blocking it. */
  for (int n=0;n<300 && SDL_AtomicGet(&catalog_requests)==requests;++n) SDL_Delay(10);
  assert(SDL_AtomicGet(&catalog_requests)>requests);
  assert(sqlite3_exec(peer.db,"COMMIT",NULL,NULL,NULL)==SQLITE_OK);
  sqlite3_stmt *indexes=NULL;
  assert(sqlite3_prepare_v2(peer.db,"SELECT count(*) FROM sqlite_master WHERE name IN "
    "('media_video_seek_v1','media_video_item_v1','media_playable_v1')",-1,&indexes,NULL)==SQLITE_OK);
  int count=0;
  for (int n=0;n<300 && count!=3;++n) {
    assert(sqlite3_step(indexes)==SQLITE_ROW);
    count=sqlite3_column_int(indexes,0);
    assert(sqlite3_reset(indexes)==SQLITE_OK);
    if (count!=3) SDL_Delay(10);
  }
  sqlite3_finalize(indexes);
  assert(count==3 && rf_media_worker_status(w).device_ready);
  assert(rf_media_store_open(&read,&peer,NULL)==RF_MEDIA_OK);
  assert(rf_media_store_get(read,RF_MEDIA_DEVICE_COPIES,&video,&row)==RF_MEDIA_MISSING);
  rf_media_store_close(read);
  close_worker(w);
  assert(rf_store_pref_set(&peer,"media-auth-v1","")==SQLITE_OK);
  rf_store_close(&peer);
}

// @relation(RF-SWT-HELM-IMG-001, scope=line, role=Test)
static void artwork_sync(RFNocProfile *p)
{
  RFStore db={0}; RFMediaWorker *w=NULL;
  assert(rf_store_open(&db,p->db)==SQLITE_OK);
  SDL_AtomicSet(&online,1); SDL_AtomicSet(&art_catalog,1);
  assert(rf_media_worker_open(&w,p,"art-sync")==RF_MEDIA_OK);
  wait_current(w);
  /* No UI, no list, no foreground artwork requests. */
  for (int n=0;n<200 && SDL_AtomicGet(&art_requests)<2;n++) SDL_Delay(10);
  assert(SDL_AtomicGet(&art_requests)==2 && !SDL_AtomicGet(&pulls));
  sqlite3_stmt *ready=NULL;
  assert(sqlite3_prepare_v2(db.db,"SELECT count(*) FROM noc_variants WHERE version=1 AND role=2",-1,&ready,NULL)==SQLITE_OK);
  int prepared=0;
  for (int i=0;i<100 && prepared!=2;++i) {
    SDL_Delay(10);
    if (sqlite3_step(ready)==SQLITE_ROW) prepared=sqlite3_column_int(ready,0);
    sqlite3_reset(ready);
  }
  sqlite3_finalize(ready);
  assert(prepared==2);
  fetch_artwork(w,"rca_fixture",RF_MEDIA_OK);
  fetch_artwork(w,"rca_cover",RF_MEDIA_OK);
  assert(SDL_AtomicGet(&art_requests)==2);
  close_worker(w);
  SDL_AtomicSet(&online,0);
  assert(rf_media_worker_open(&w,p,"art-sync")==RF_MEDIA_OK);
  for (int n=0;n<200 && !rf_media_worker_status(w).catalog_ready;n++) SDL_Delay(10);
  fetch_artwork(w,"rca_fixture",RF_MEDIA_OK);
  close_worker(w);
  /* Model the normal trim operation: drop payload, keep the scheduling marker. */
  assert(sqlite3_exec(db.db,"UPDATE noc_assets SET size=0,content=NULL WHERE event='rca_fixture'",NULL,NULL,NULL)==SQLITE_OK);
  assert(sqlite3_changes(db.db)==1);
  SDL_AtomicSet(&online,1);
  assert(rf_media_worker_open(&w,p,"art-sync")==RF_MEDIA_OK);
  wait_current(w);
  SDL_Delay(300);
  assert(SDL_AtomicGet(&art_requests)==2);
  RFMediaKey predicted={"rec","rca_fixture"},got={0};
  assert(rf_media_worker_artwork_ahead(w,&predicted)==RF_MEDIA_PENDING);
  unsigned char *rgba=NULL;
  int width,height;
  RFMediaResult miss=RF_MEDIA_PENDING;
  for (int i=0;i<100;++i) {
    if (rf_media_worker_artwork_take(w,&got,&rgba,&width,&height,&miss)==RF_MEDIA_OK) break;
    SDL_Delay(10);
  }
  assert(miss==RF_MEDIA_MISSING && !rgba && SDL_AtomicGet(&art_requests)==2);
  fetch_artwork(w,"rca_fixture",RF_MEDIA_OK);
  assert(SDL_AtomicGet(&art_requests)==3);
  close_worker(w);
  /* Even a denied artwork endpoint must yield to other work, rather than
   * hammering a still-authorized catalog and immediately trying again. */
  assert(sqlite3_exec(db.db,"UPDATE noc_assets SET size=0,content=NULL,due=0 WHERE event='rca_cover'",NULL,NULL,NULL)==SQLITE_OK);
  SDL_AtomicSet(&art_catalog,2);
  assert(rf_media_worker_open(&w,p,"art-sync")==RF_MEDIA_OK);
  for (int n=0;n<200 && !rf_media_worker_status(w).artwork.deferred && SDL_AtomicGet(&art_requests)<6;n++) SDL_Delay(10);
  assert(rf_media_worker_status(w).artwork.deferred==1 && SDL_AtomicGet(&art_requests)==4);
  close_worker(w);
  SDL_AtomicSet(&art_catalog,0);
  rf_store_close(&db);
}

static void thumbnail_budget(void)
{
  int w=512,h=512;
  unsigned char *rgba=malloc(4*w*h);
  assert(rgba);
  for (int i=0;i<w*h;i++) memset(rgba+4*i,i%2 ? 200 : 100,4);
  rf_media_thumbnail(rgba,&w,&h);
  assert(w==256 && h==256 && (size_t)w*h*4*RF_MEDIA_ARTWORK_SLOTS<=16u*1024*1024);
  for (int i=0;i<w*h*4;i++) assert(rgba[i]==150);
  w=320; h=180;
  rf_media_thumbnail(rgba,&w,&h);
  assert(w==320 && h==180); /* Keep ordinary video thumbnails at source resolution. */
  free(rgba);
}

int main(int argc,char **argv)
{
  assert(argc==3);
  thumbnail_budget();
  RFNocProfile p={0};
  assert(strlen(argv[1])<sizeof p.db && strlen(argv[2])<sizeof p.db);
  strcpy(p.db,argv[1]);
  const char *focused=getenv("RF_MEDIA_LANE_CASE");
  if (focused) {
    RFStore db={0};
    assert(rf_store_open(&db,p.db)==SQLITE_OK);
    rf_store_close(&db);
    if (!strcmp(focused,"artwork")) artwork_sync(&p);
    else if (!strcmp(focused,"replay")) repeated_offline_plays(&p,1);
    else if (!strcmp(focused,"retry")) unaccepted_acquisition_can_be_cancelled(&p);
    else if (!strcmp(focused,"retained")) journal_capacity(&p,1);
    else if (!strcmp(focused,"tombstones")) journal_capacity(&p,0);
    else if (!strcmp(focused,"ranges")) range_offset_hot_path(&p);
    else if (!strcmp(focused,"startup")) startup_recovers_after_writer_releases(&p);
    else assert(!"unknown lane case");
    return 0;
  }
  startup_recovers_after_writer_releases(&p);
  offline_access(&p);
  artwork_sync(&p);
  RFMediaWorker *w=NULL;
  SDL_AtomicSet(&online,1);
  assert(rf_media_worker_open(&w,&p,"fixture")==RF_MEDIA_OK);
  wait_current(w);
  link_resolution(w);
  fetch_artwork(w,"rca_fixture",RF_MEDIA_OK);
  fetch_artwork(w,"rca_malformed",RF_MEDIA_CORRUPT);
  SDL_AtomicSet(&revoked,1);
  fetch_artwork(w,"rca_fixture",RF_MEDIA_DENIED);
  assert(rf_media_worker_status(w).access==RF_ACCESS_REJECTED);
  uint64_t ticket=0;
  const RFMediaRequest acquire={.action=RF_MEDIA_ACQUIRE,.key=video};
  assert(rf_media_worker_post(w,&acquire,&ticket)==RF_MEDIA_DENIED && !ticket);
  assert(rf_media_worker_post(w,&(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video},&ticket)==RF_MEDIA_DENIED && !ticket);
  RFMediaObservation obs={.kind=RF_MEDIA_OBS_PLAYED,.item=video,.play_id=1,.sequence=1,.basis="0:7",
      .position_ms=0,.duration_ms=600000};
  assert(rf_media_worker_observe(w,&obs)==RF_MEDIA_DENIED);
  assert(rf_media_worker_artwork(w,&(RFMediaKey){"rec","rca_fixture"})==RF_MEDIA_DENIED);
  SDL_AtomicSet(&revoked,0);
  rf_media_worker_foreground(w,1);
  wait_current(w);
  assert(rf_media_worker_status(w).access==RF_ACCESS_CONFIRMED);
  assert(!SDL_AtomicGet(&pulls));
  post(w,(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video});
  copy_state(w,3);
  assert(SDL_AtomicGet(&pulls)==1);
  close_worker(w);

  SDL_AtomicSet(&online,0);
  strcpy(p.db,argv[2]); /* Cache was deleted; device journal and bytes survived. */
  RFStore db={0}; RFMediaStore *store=NULL; RFMediaRow row={0};
  assert(rf_store_open(&db,p.db)==SQLITE_OK); /* Owner bootstraps the replacement. */
  assert(rf_media_worker_open(&w,&p,"fixture")==RF_MEDIA_OK);
  copy_state(w,3);
  assert(rf_media_store_open(&store,&db,NULL)==RF_MEDIA_OK);
  assert(rf_media_store_get(store,RF_MEDIA_DEVICE_COPIES,&video,&row)==RF_MEDIA_OK);
  assert(row.device_playable && rf_media_wire_copy_equal(&row.entry.copy,&copy));
  /* A video-only cache needs neither a podcast schema nor a network connection. */
  assert(rf_media_store_playable_count(store)==1);
  assert(rf_media_worker_storage(w,RF_STORAGE_REFRESH,NULL)==RF_MEDIA_PENDING);
  for (int i=0;i<400 && rf_media_worker_status(w).storage.pending;++i) SDL_Delay(10);
  RFStorageReport saved=rf_media_worker_status(w).storage;
  assert(saved.local && !saved.remote && saved.bytes[RF_STORAGE_VIDEO]==3);
  RFStorageReport stale=saved;
  stale.basis[RF_STORAGE_VIDEO][0]='!';
  assert(rf_media_worker_storage(w,RF_STORAGE_VIDEO,&stale)==RF_MEDIA_STALE);
  assert(rf_media_worker_storage(w,RF_STORAGE_VIDEO,&saved)==RF_MEDIA_PENDING);
  copy_state(w,0);
  assert(!rf_media_store_playable_count(store));
  assert(rf_media_store_get(store,RF_MEDIA_DEVICE_COPIES,&video,&row)==RF_MEDIA_MISSING);
  assert(SDL_AtomicGet(&pulls)==1);
  rf_media_store_close(store); rf_store_close(&db);
  close_worker(w);
  offline_replay(&p);
  reuse_processing_acquisition(&p);
  resumed_range(&p);
  cancelled_range(&p);
  range_offset_hot_path(&p);
  corrupt_copy_reconciliation(&p);
  for (int scenario=1;scenario<=3;++scenario) repeated_offline_plays(&p,scenario);
  unaccepted_acquisition_can_be_cancelled(&p);
  journal_capacity(&p,0);
  journal_capacity(&p,1);
}
// @relation(RF-SWT-MEDIA-HELM-007, RF-SWT-MEDIA-HELM-008, RF-SWT-MEDIA-HELM-009, RF-SWT-MEDIA-HELM-013, scope=range_end)
