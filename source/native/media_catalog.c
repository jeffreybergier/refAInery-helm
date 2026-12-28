#include "media_wire.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

#define FIELD(name) cJSON_GetObjectItemCaseSensitive(j,name)
#define BIT(a) RF_MEDIA_ACTION_BIT(RF_MEDIA_##a)
#define PAGE_ROWS 64
#define MAX_PAGES 1024
#define MAX_IDENTITIES (MAX_PAGES * PAGE_ROWS * 2u)

typedef struct {
  char id[129], video[129], playlist[129];
  uint64_t entries, downloaded, seen, ready, ordinal;
  int has_file;
} Identity;

typedef struct {
  Identity *ids;
  size_t count, cap;
  uint64_t epoch, ordinal;
  char playlist[129], previous_id[129];
  unsigned rank;
  int64_t refreshed;
} Walk;

static const char *text(const cJSON *j)
{
  return cJSON_IsString(j) ? j->valuestring : NULL;
}

static int is(const cJSON *j,const char *s)
{
  return cJSON_IsString(j) && !strcmp(j->valuestring,s);
}

static int option(const cJSON *j, const char *const *names, size_t count)
{
  for (size_t i=0;i<count;++i) if (is(j,names[i])) return (int)i;
  return -1;
}
#define OPTION(j, ...) option((j),(const char *const[]){__VA_ARGS__},sizeof((const char *const[]){__VA_ARGS__})/sizeof(char *))

static int key(const cJSON *j,const char *prefix,RFMediaKey *out,int nullable)
{
  if (nullable && cJSON_IsNull(j)) return 1;
  const char *s=text(j);
  if (!s || !rf_media_wire_id(s,prefix)) return 0;
  rf_media_wire_set_key(out,s);
  return 1;
}

static int label(const cJSON *j,char out[RF_MEDIA_TEXT_CAP])
{
  if (cJSON_IsNull(j)) return 1;
  const char *s=text(j);
  if (!s || strlen(s)>=RF_MEDIA_TEXT_CAP) return 0;
  strcpy(out,s);
  return 1;
}

static int number(const cJSON *j,int64_t *out)
{
  *out=-1;
  if (cJSON_IsNull(j)) return 1;
  uint64_t n;
  if (!rf_media_wire_uint(j,&n)) return 0;
  *out=(int64_t)n;
  return 1;
}

static int component(const char *s,int len)
{
  int n=0;
  for (int i=0;i<len;++i) {
    if (s[i]<'0' || s[i]>'9') return -1;
    n=n*10+s[i]-'0';
  }
  return n;
}

static int timestamp(const cJSON *j,int64_t *out,int nullable,int day_only)
{
  *out=-1;
  if (nullable && cJSON_IsNull(j)) return 1;
  const char *s=text(j);
  size_t n=s ? strlen(s) : 0;
  if ((n!=24 && !(day_only && n==10)) || s[4]!='-' || s[7]!='-') return 0;
  int y=component(s,4), m=component(s+5,2), d=component(s+8,2);
  static const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
  int leap=!(y%4) && (y%100 || !(y%400));
  if (y<1 || m<1 || m>12 || d<1 || d>days[m-1]+(m==2 && leap)) return 0;
  int day=d-1;
  for (int i=1;i<m;++i) day+=days[i-1]+(i==2 && leap);
  int years=y-1;
  int epoch=1969;
  int64_t total=365LL*(years-epoch)+(years/4-years/100+years/400)-(epoch/4-epoch/100+epoch/400)+day;
  *out=total*86400000;
  if (n==10) return 1;
  if (s[10]!='T' || s[13]!=':' || s[16]!=':' || s[19]!='.' || s[23]!='Z') return 0;
  int h=component(s+11,2), min=component(s+14,2), sec=component(s+17,2), ms=component(s+20,3);
  if (h<0 || h>23 || min<0 || min>59 || sec<0 || sec>59 || ms<0) return 0;
  *out+=((h*60+min)*60+sec)*1000+ms;
  return 1;
}

static int available(const cJSON *j, RFMediaAvailability *out)
{
  int n=OPTION(j,"unknown","available","private","deleted","restricted","unavailable");
  if (n<0) return 0;
  *out=n==0 ? RF_MEDIA_UNKNOWN : n==1 ? RF_MEDIA_AVAILABLE : RF_MEDIA_UNAVAILABLE;
  return 1;
}

static Identity *remember(Walk *w,const char *id)
{
  if (w->count>=MAX_IDENTITIES) return NULL;
  if (w->count==w->cap) {
    size_t cap=w->cap ? 2*w->cap : PAGE_ROWS;
    Identity *ids=realloc(w->ids, cap*sizeof *ids);
    if (!ids) return NULL;
    w->ids=ids; w->cap=cap;
  }
  Identity *entry=&w->ids[w->count++];
  *entry=(Identity){0};
  strcpy(entry->id,id);
  return entry;
}

static int compare_id(const void *a,const void *b)
{
  return strcmp(((const Identity *)a)->id,((const Identity *)b)->id);
}

static Identity *find(Walk *w,const char *id)
{
  Identity needle={0};
  strcpy(needle.id,id);
  return bsearch(&needle,w->ids,w->count,sizeof needle,compare_id);
}

static int compare_occurrence(const void *a,const void *b)
{
  const Identity *left=a, *right=b;
  int group=strcmp(left->playlist,right->playlist);
  if (group) return group;
  return (left->ordinal>right->ordinal)-(left->ordinal<right->ordinal);
}

static int references(Walk *w)
{
  if (!w->count) return 1;
  qsort(w->ids,w->count,sizeof *w->ids,compare_id);
  for (size_t i=0;i<w->count;++i) {
    Identity *row=&w->ids[i];
    if (i && !strcmp(row->id,row[-1].id)) return 0;
    Identity *video=row->video[0] ? find(w,row->video) : NULL;
    if (row->video[0] && !video) return 0;
    if (row->playlist[0]) {
      Identity *parent=find(w,row->playlist);
      if (!parent) return 0;
      ++parent->seen;
      if (video && video->has_file) ++parent->ready;
    }
  }
  for (size_t i=0;i<w->count;++i)
    if (w->ids[i].seen!=w->ids[i].entries || w->ids[i].ready!=w->ids[i].downloaded) return 0;
  qsort(w->ids,w->count,sizeof *w->ids,compare_occurrence);
  for (size_t i=1;i<w->count;++i) {
    const Identity *row=&w->ids[i];
    if (row->playlist[0] && !strcmp(row->playlist,row[-1].playlist) && row->ordinal!=row[-1].ordinal+1) return 0;
  }
  return 1;
}

// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-030, scope=line, role=Implementation)
static int sync(const cJSON *j,Walk *w,RFMediaRow *row)
{
  int state=OPTION(FIELD("state"),"never","refreshing","current","backoff","failed","blocked");
  uint64_t bytes;
  const cJSON *failure=FIELD("failure");
  int reason=cJSON_IsNull(failure) ? 0 : 1+OPTION(failure,"missing_credentials","invalid_credentials","expired_credentials",
    "rejected_credentials","extractor_missing","extraction_failed","throttled","network","pagination");
  if (state<0 || (!reason && !cJSON_IsNull(failure)) || !timestamp(FIELD("lastAttemptAt"),&row->activity_ms,1,0) ||
      !timestamp(FIELD("lastSuccessAt"),&w->refreshed,1,0) ||
      !timestamp(FIELD("nextEligibleAt"),&row->next_eligible_ms,1,0) ||
      !rf_media_wire_uint(FIELD("historyEpoch"),&w->epoch) || !rf_media_wire_uint(FIELD("completeBytes"),&bytes) ||
      !rf_media_wire_uint(FIELD("incompleteBytes"),&bytes)) return 0;
  const RFMediaRefresh states[]={RF_MEDIA_REFRESH_UNKNOWN,RF_MEDIA_REFRESH_RUNNING,RF_MEDIA_REFRESH_CURRENT,
      RF_MEDIA_REFRESH_BACKOFF,RF_MEDIA_REFRESH_FAILED,RF_MEDIA_REFRESH_BLOCKED};
  row->key=RF_MEDIA_SYNC_KEY;
  row->refresh=states[state];
  row->sync_failure=(RFMediaSyncFailure)reason;
  row->refreshed_ms=w->refreshed;
  snprintf(row->basis,sizeof row->basis,"0:%" PRIu64,w->epoch);
  return 1;
}

static int video(const cJSON *j,RFMediaRow *row,uint64_t epoch,unsigned actions)
{
  RFMediaEntry *entry=&row->entry;
  entry->label.item=row->key;
  if (!label(FIELD("title"),entry->label.title) || !label(FIELD("channel"),entry->label.channel) ||
      !key(FIELD("artworkId"),"rca_",&entry->label.artwork,1) || !timestamp(FIELD("publishedAt"),&row->published_ms,1,1) ||
      !number(FIELD("durationMs"),&entry->duration_ms) || !entry->duration_ms || !available(FIELD("availability"),&row->source)) return 0;
  const cJSON *file=FIELD("file"), *view=FIELD("view");
  if (!cJSON_IsObject(view) || (!cJSON_IsNull(file) && !cJSON_IsObject(file))) return 0;
  if (cJSON_IsObject(file)) {
    const cJSON *j=file;
    RFMediaCopy *copy=&row->rec_copy;
    const char *revision=text(FIELD("revision"));
    copy->item=row->key;
    if (!key(FIELD("id"),"rcf_",&copy->representation,0) || !is(FIELD("mime"),"video/mp4") ||
        !revision || !rf_media_wire_id(revision,"rv_") || !rf_media_wire_uint(FIELD("total"),&copy->bytes) || !copy->bytes) return 0;
    strcpy(copy->revision,revision);
    strcpy(copy->mime,"video/mp4");
  }
  j=view;
  uint64_t version;
  int64_t position;
  if (!rf_media_wire_uint(FIELD("version"),&version) || !number(FIELD("positionMs"),&position) ||
      !cJSON_IsBool(FIELD("viewed")) || !cJSON_IsBool(FIELD("completed"))) return 0;
  row->viewed=cJSON_IsTrue(FIELD("viewed")); row->completed=cJSON_IsTrue(FIELD("completed"));
  int64_t duration=entry->duration_ms;
  entry->bookmark_ms=!row->completed && duration>480000 && position>=0 && position*10>duration &&
    position*10<duration*9 ? position : -1;
  snprintf(entry->viewing_basis,sizeof entry->viewing_basis,"%" PRIu64 ":%" PRIu64,version,epoch);
  if (row->rec_copy.bytes || ((actions&BIT(ACQUIRE)) && row->source==RF_MEDIA_AVAILABLE)) row->actions|=actions&BIT(DEVICE_DOWNLOAD);
  if (row->source==RF_MEDIA_AVAILABLE) row->actions|=actions&BIT(ACQUIRE);
  return 1;
}

static int job(const cJSON *j,RFMediaRow *row,unsigned actions)
{
  int n=OPTION(FIELD("state"),"queued","downloading","processing","paused","completed","failed","cancelled");
  int64_t total, eta;
  const cJSON *failure=FIELD("failure");
  int reason=cJSON_IsNull(failure) ? 0 : 1+OPTION(failure,"unavailable","blocked","provider_failed","invalid_media","no_space","interrupted");
  if (n<0 || (!reason && !cJSON_IsNull(failure)) ||
      !timestamp(FIELD("updatedAt"),&row->activity_ms,0,0) || !rf_media_wire_uint(FIELD("bytes"),&row->done_bytes) ||
      !number(FIELD("total"),&total) || !number(FIELD("etaSeconds"),&eta)) return 0;
  static const RFMediaJobState states[]={RF_MEDIA_JOB_QUEUED,RF_MEDIA_JOB_ACQUIRING,RF_MEDIA_JOB_PROCESSING,
      RF_MEDIA_JOB_PAUSED,RF_MEDIA_JOB_COMPLETE,RF_MEDIA_JOB_FAILED,RF_MEDIA_JOB_CANCELLED};
  row->state=states[n]; row->total_bytes=total<0 ? 0 : (uint64_t)total;
  row->total_known=total>=0;
  row->eta_seconds=eta;
  row->job_failure=(RFMediaJobFailure)reason;
  row->job=row->key;
  row->error=is(failure,"no_space") ? RF_MEDIA_SPACE : is(failure,"unavailable") ? RF_MEDIA_MISSING :
    is(failure,"blocked") ? RF_MEDIA_DENIED : !cJSON_IsNull(failure) ? RF_MEDIA_IO : RF_MEDIA_OK;
  unsigned allowed=n<=2 ? BIT(REC_PAUSE)|BIT(REC_CANCEL) : n==3 ? BIT(REC_RESUME)|BIT(REC_CANCEL) :
    n>=5 ? BIT(REC_RETRY) : 0;
  row->actions=actions&allowed;
  return 1;
}

static unsigned kind(const cJSON *j)
{
  if (is(FIELD("type"),"status")) {
    int n=OPTION(FIELD("kind"),"sync","job","history");
    return n<0 ? 0u : 1u+(unsigned)n;
  }
  int n=OPTION(FIELD("type"),"playlist","video","entry");
  return n<0 ? 0u : 4u+(unsigned)n;
}

static int normalize(const cJSON *j,Walk *w,RFMediaRow *row,RFMediaTable *table,unsigned actions)
{
  unsigned rank=kind(j);
  if (!rank || rank<w->rank || (!w->rank && rank!=1) || (w->rank && rank==1)) return 0;
  if (rank!=w->rank) w->previous_id[0]=0;
  w->rank=rank;
  row->eta_seconds=row->next_eligible_ms=-1;
  if (rank==1) { *table=RF_MEDIA_SYNC; return sync(j,w,row); }
  static const char *const prefixes[]={"rcj_","rch_","ytp_","ytv_","yte_"};
  const RFMediaTable tables[]={RF_MEDIA_REC_JOBS,RF_MEDIA_HISTORY,RF_MEDIA_PLAYLISTS,RF_MEDIA_ITEMS,RF_MEDIA_OCCURRENCES};
  *table=tables[rank-2];
  row->activity_ms=row->published_ms=row->refreshed_ms=-1;
  row->entry.duration_ms=row->entry.bookmark_ms=-1;
  if (!key(FIELD("id"),prefixes[rank-2],&row->key,0)) return 0;
  if (rank!=6) {
    if (strcmp(w->previous_id,row->key.id)>=0) return 0;
    strcpy(w->previous_id,row->key.id);
  }
  Identity *identity=remember(w,row->key.id);
  if (!identity) return 0;
  if (rank==2 || rank==3 || rank==6) {
    if (!key(FIELD("videoId"),"ytv_",&row->entry.label.item,rank==6)) return 0;
    strcpy(identity->video,row->entry.label.item.id);
  }
  switch (rank) {
    case 2: return job(j,row,actions);
    case 3:
      snprintf(row->basis,sizeof row->basis,"0:%" PRIu64,w->epoch);
      row->actions=actions&BIT(HISTORY_REMOVE);
      row->completed=cJSON_IsTrue(FIELD("completed"));
      return cJSON_IsBool(FIELD("completed")) && timestamp(FIELD("playedAt"),&row->activity_ms,0,0);
    case 4: {
      int refresh=OPTION(FIELD("syncState"),"current","stale","unconfirmed");
      int playlist_kind=OPTION(FIELD("kind"),"watch-later","liked","playlist");
      if (refresh<0 || playlist_kind<0 ||
          !label(FIELD("title"),row->entry.label.title) || !key(FIELD("artworkId"),"rca_",&row->entry.label.artwork,1) ||
          !rf_media_wire_uint(FIELD("entryCount"),&row->entry_count) || !rf_media_wire_uint(FIELD("downloadedCount"),&row->rec_count) ||
          row->rec_count>row->entry_count) return 0;
      identity->entries=row->entry_count; identity->downloaded=row->rec_count;
      row->playlist_kind=(RFMediaPlaylistKind)(playlist_kind+1);
      row->refresh=refresh==0 ? RF_MEDIA_REFRESH_CURRENT :
        refresh==1 ? RF_MEDIA_REFRESH_INCOMPLETE : RF_MEDIA_REFRESH_UNKNOWN;
      row->refreshed_ms=w->refreshed;
      if (refresh!=2) {
        row->source=RF_MEDIA_AVAILABLE; /* confirmed membership, even if stale */
        row->actions=actions&BIT(ACQUIRE_PLAYLIST);
      }
      return 1;
    }
    case 5:
      if (!video(j,row,w->epoch,actions)) return 0;
      identity->has_file=row->rec_copy.bytes!=0;
      return !identity->has_file || remember(w,row->rec_copy.representation.id)!=NULL;
    case 6:
      if (!key(FIELD("playlistId"),"ytp_",&row->playlist,0) || !rf_media_wire_uint(FIELD("ordinal"),&row->ordinal) ||
          !available(FIELD("availability"),&row->source) || !label(FIELD("title"),row->entry.label.title)) return 0;
      strcpy(identity->playlist,row->playlist.id);
      identity->ordinal=row->ordinal;
      row->occurrence=row->entry.occurrence=row->key;
      if (strcmp(w->playlist,row->playlist.id)) {
        if (row->ordinal || strcmp(w->playlist,row->playlist.id)>0) return 0;
        strcpy(w->playlist,row->playlist.id);
      } else if (row->ordinal!=w->ordinal+1) return 0;
      w->ordinal=row->ordinal;
      return 1;
  }
  return 0;
}

static RFMediaResult stage(RFMediaStore *store,const cJSON *rows,Walk *w,unsigned actions,RFMediaRow *row)
{
  const cJSON *j;
  cJSON_ArrayForEach(j,rows) {
    *row=(RFMediaRow){0};
    RFMediaTable table=RF_MEDIA_ITEMS;
    if (!normalize(j,w,row,&table,actions)) return RF_MEDIA_CORRUPT;
    RFMediaChange change={.table=table,.key=row->key,.row=row};
    RFMediaResult r=rf_media_store_snapshot_stage(store,&change,1);
    if (r!=RF_MEDIA_OK) return r;
    if (table==RF_MEDIA_ITEMS && row->rec_copy.bytes) {
      row->done_bytes=row->total_bytes=row->rec_copy.bytes;
      row->actions=actions&(BIT(REC_REMOVE)|BIT(DEVICE_DOWNLOAD));
      change.table=RF_MEDIA_REC_COPIES;
      r=rf_media_store_snapshot_stage(store,&change,1);
      if (r!=RF_MEDIA_OK) return r;
    }
  }
  return RF_MEDIA_OK;
}

// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-003, RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-005, RF-SW-MEDIA-HELM-028, scope=range_start, role=Implementation)
RFMediaResult rf_media_wire_catalog(const RFNoc *noc,RFMediaStore *store,unsigned actions,
    RFNocMediaCancelled cancelled,void *context,uint64_t *history_epoch)
{
  char (*cursors)[257]=calloc(MAX_PAGES,sizeof *cursors);
  RFMediaRow *row=malloc(sizeof *row);
  Walk w={0};
  RFMediaResult r=cursors && row ? rf_media_store_snapshot_begin(store) : RF_MEDIA_NOMEM;
  if (r!=RF_MEDIA_OK) goto done;
  for (size_t n=0;n<MAX_PAGES;++n) {
    if (cancelled && cancelled(context)) { r=RF_MEDIA_BUSY; break; }
    char path[300]="/api/rec/catalog";
    if (n) snprintf(path,sizeof path,"/api/rec/catalog?cursor=%s",cursors[n]);
    RFResponse response={0};
    int delivered=rf_noc_request(noc,path,NULL,&response);
    if (cancelled && cancelled(context)) {
      rf_noc_response_free(&response);
      r=RF_MEDIA_BUSY;
      break;
    }
    if (!delivered || response.status!=200) {
      r=rf_media_wire_http(delivered,response.status);
      rf_noc_response_free(&response);
      break;
    }
    cJSON *j=rf_media_wire_json(&response,RF_MEDIA_PAGE_BYTES);
    rf_noc_response_free(&response);
    const cJSON *echo=FIELD("cursor"), *next=FIELD("next"), *rows=FIELD("rows");
    int last=cJSON_IsNull(next), count=cJSON_GetArraySize(rows), valid=1;
    const char *token=text(next);
    if ((!n ? !cJSON_IsNull(echo) : !is(echo,cursors[n])) || !cJSON_IsArray(rows) || count>PAGE_ROWS ||
        (!last && (!token || !rf_media_wire_token(token,256) || !count || n+1==MAX_PAGES))) valid=0;
    if (valid && !last) {
      for (size_t k=1;k<=n;++k) if (!strcmp(cursors[k],token)) valid=0;
      if (valid) strcpy(cursors[n+1],token);
    }
    r=valid ? stage(store,rows,&w,actions,row) : RF_MEDIA_CORRUPT;
    cJSON_Delete(j);
    if (r!=RF_MEDIA_OK) break;
    if (last) {
      if (!w.rank || !references(&w)) r=RF_MEDIA_CORRUPT;
      else if (cancelled && cancelled(context)) r=RF_MEDIA_BUSY;
      else r=rf_media_store_snapshot_publish(store);
      if (r==RF_MEDIA_OK && history_epoch) *history_epoch=w.epoch;
      break;
    }
  }
  if (r!=RF_MEDIA_OK) rf_media_store_snapshot_abort(store);
done:
  free(w.ids); free(row); free(cursors);
  return r;
}
// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-003, RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-005, RF-SW-MEDIA-HELM-028, scope=range_end)
