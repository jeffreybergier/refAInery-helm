#include "media_wire.h"

#include <inttypes.h>
#include <stdio.h>

static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";

int rf_media_wire_token(const char *s, size_t max)
{
  size_t n = 0;
  while (s[n] && n < max && strchr(alphabet, s[n])) ++n;
  return n && !s[n];
}

int rf_media_wire_id(const char *s, const char *prefix)
{
  size_t n = strlen(prefix);
  return !strncmp(s, prefix, n) && rf_media_wire_token(s+n, 128-n);
}

int rf_media_wire_key(const RFMediaKey *key, const char *prefix)
{
  return !strncmp(key->scope,"rec",4) && rf_media_wire_id(key->id,prefix);
}

void rf_media_wire_set_key(RFMediaKey *key, const char *id)
{
  if (id) { strcpy(key->scope,"rec"); strcpy(key->id,id); }
}

int rf_media_wire_copy(const RFMediaCopy *copy)
{
  return rf_media_wire_key(&copy->item,"ytv_") && rf_media_wire_key(&copy->representation,"rcf_") &&
    rf_media_wire_id(copy->revision,"rv_") && !strncmp(copy->mime,"video/mp4",10) &&
    copy->bytes && copy->bytes <= RF_MEDIA_WIRE_BYTES;
}

int rf_media_wire_copy_equal(const RFMediaCopy *a, const RFMediaCopy *b)
{
  return rf_media_wire_copy(a) && rf_media_wire_copy(b) && a->bytes == b->bytes &&
    !strcmp(a->item.id,b->item.id) && !strcmp(a->representation.id,b->representation.id) &&
    !strcmp(a->revision,b->revision);
}

static int decimal(const char **p, uint64_t *out)
{
  if (**p < '0' || **p > '9' || (**p == '0' && (*p)[1] >= '0' && (*p)[1] <= '9')) return 0;
  uint64_t n = 0;
  do {
    unsigned digit = (unsigned)(*(*p)++ - '0');
    if (n > (RF_MEDIA_WIRE_BYTES - digit)/10) return 0;
    n = n*10 + digit;
  } while (**p >= '0' && **p <= '9');
  *out = n;
  return 1;
}

int rf_media_wire_basis(const char *s, uint64_t *version, uint64_t *epoch)
{
  return decimal(&s,version) && *s++ == ':' && decimal(&s,epoch) && !*s;
}

int rf_media_wire_uint(const cJSON *j, uint64_t *out)
{
  if (!cJSON_IsNumber(j) || !(j->valuedouble >= 0 && j->valuedouble <= (double)RF_MEDIA_WIRE_BYTES)) return 0;
  *out = (uint64_t)j->valuedouble;
  return (double)*out == j->valuedouble;
}

/* cJSON exposes C strings: disallow NULs before decoding and bound parser depth. */
static int json_bytes(const char *s, size_t n)
{
  unsigned depth=0, remaining=0, low=128, high=191;
  int string=0;
  for (size_t i=0;i<n;++i) {
    unsigned c=(unsigned char)s[i];
    if (remaining) {
      if (c < low || c > high) return 0;
      --remaining; low=128; high=191;
      continue;
    }
    if (c >= 128) {
      if (!string || c < 194 || c > 244) return 0;
      remaining=c<224 ? 1 : c<240 ? 2 : 3;
      if (c==224) low=160;
      if (c==237) high=159;
      if (c==240) low=144;
      if (c==244) high=143;
    } else if (!c || (c < 32 && (string || !strchr("\r\n\t",(int)c)))) return 0;
    else if (c=='"') string=!string;
    else if (string && c=='\\') {
      if (++i==n || !strchr("\"\\/bfnrtu",s[i]) || !s[i]) return 0;
      if (s[i]=='u' && i+4<n && !memcmp(s+i+1,"0000",4)) return 0;
    } else if (!string && (c=='[' || c=='{')) {
      if (++depth>16) return 0;
    } else if (!string && (c==']' || c=='}')) {
      if (!depth) return 0;
      --depth;
    }
  }
  return !remaining && !depth && !string;
}

static int unique_fields(const cJSON *j)
{
  unsigned count=0;
  for (const cJSON *a=j->child;a;a=a->next) {
    if (++count>128 || !unique_fields(a)) return 0;
    if (!a->string) continue;
    for (const cJSON *b=j->child;b!=a;b=b->next)
      if (b->string && !strcmp(a->string,b->string)) return 0;
  }
  return 1;
}

cJSON *rf_media_wire_json(const RFResponse *response, size_t cap)
{
  if (!response->data || !response->length || response->length>cap ||
      !json_bytes(response->data,response->length)) return NULL;
  const char *end=NULL;
  cJSON *j=cJSON_ParseWithLengthOpts(response->data,response->length+1,&end,1);
  if (!cJSON_IsObject(j) || end!=response->data+response->length || !unique_fields(j)) {
    cJSON_Delete(j); return NULL;
  }
  return j;
}

RFMediaResult rf_media_wire_http(int delivered, long status)
{
  if (!delivered) return RF_MEDIA_OFFLINE;
  switch (status) {
    case 401: case 403: return RF_MEDIA_DENIED;
    case 404: return RF_MEDIA_MISSING;
    case 409: return RF_MEDIA_STALE;
    case 400: case 405: case 413: case 415: case 416: return RF_MEDIA_INVALID;
    case 503: return RF_MEDIA_UNSUPPORTED;
    default: return RF_MEDIA_IO;
  }
}

// @relation(RF-SW-MEDIA-HELM-010, scope=range_start, role=Implementation)
RFMediaResult rf_media_wire_range(const RFMediaCopy *copy, uint64_t offset, size_t length,
    const RFNocMediaResponse *response)
{
  if (!length || offset>=copy->bytes || length>copy->bytes-offset || !rf_media_wire_copy(copy)) return RF_MEDIA_INVALID;
  if (response->status!=206) return response->status==200 ? RF_MEDIA_CORRUPT : rf_media_wire_http(1,response->status);
  char interval[96], etag[132], bytes[32];
  snprintf(interval,sizeof interval,"bytes %" PRIu64 "-%" PRIu64 "/%" PRIu64,offset,offset+length-1,copy->bytes);
  snprintf(etag,sizeof etag,"\"%s\"",copy->revision);
  snprintf(bytes,sizeof bytes,"%zu",length);
  return response->length==length && !strcmp(response->content_length,bytes) &&
    !strcmp(response->content_range,interval) && !strcmp(response->etag,etag) &&
    !strcmp(response->content_type,copy->mime) ? RF_MEDIA_OK : RF_MEDIA_CORRUPT;
}
// @relation(RF-SW-MEDIA-HELM-010, scope=range_end)

static int uuid(const char *s)
{
  for (size_t i=0;i<36;++i) {
    if (i==8 || i==13 || i==18 || i==23) { if (s[i]!='-') return 0; }
    else if (!s[i] || !strchr("0123456789abcdef",s[i])) return 0;
  }
  return !s[36] && s[14]=='4' && strchr("89ab",s[19]);
}

static const struct { const char *action, *prefix; } controls[] = {
  [RF_MEDIA_REFRESH]={"refresh",NULL}, [RF_MEDIA_ACQUIRE]={"download","ytv_"},
  [RF_MEDIA_ACQUIRE_PLAYLIST]={"playlist","ytp_"}, [RF_MEDIA_DEVICE_DOWNLOAD]={"download","ytv_"},
  [RF_MEDIA_REC_PAUSE]={"pause","rcj_"}, [RF_MEDIA_REC_RESUME]={"resume","rcj_"},
  [RF_MEDIA_REC_CANCEL]={"cancel","rcj_"}, [RF_MEDIA_REC_RETRY]={"retry","rcj_"},
  [RF_MEDIA_REC_REMOVE]={"remove","rcf_"}, [RF_MEDIA_HISTORY_REMOVE]={"forget","rch_"},
  [RF_MEDIA_HISTORY_CLEAR]={"clear",NULL}, [RF_MEDIA_SEND_OBSERVATION]={"view","ytv_"}
};

static const RFMediaKey *target(const RFMediaRequest *r)
{
  if (r->action==RF_MEDIA_REC_REMOVE) return &r->copy.representation;
  if (r->action==RF_MEDIA_SEND_OBSERVATION) return &r->observation.item;
  return &r->key;
}

// @relation(RF-SW-MEDIA-HELM-007, scope=range_start, role=Implementation)
// @relation(RF-SW-MEDIA-HELM-029, scope=range_start, role=Implementation)
int rf_media_wire_control(const RFMediaIntent *i, char body[4097])
{
  unsigned a=(unsigned)i->request.action;
  if (a>=sizeof controls/sizeof *controls || !controls[a].action || !uuid(i->id) || !i->frozen) return 0;
  const char *prefix=controls[a].prefix;
  const RFMediaKey *key=target(&i->request);
  if (prefix ? !rf_media_wire_key(key,prefix) : (key->id[0] || key->scope[0])) return 0;
  char id[132]="null", extras[512]="";
  if (prefix) snprintf(id,sizeof id,"\"%s\"",key->id);
  if (a==RF_MEDIA_REC_REMOVE) {
    if (!rf_media_wire_id(i->request.copy.revision,"rv_")) return 0;
    snprintf(extras,sizeof extras,",\"revision\":\"%s\"",i->request.copy.revision);
  }
  if (a==RF_MEDIA_HISTORY_CLEAR || a==RF_MEDIA_HISTORY_REMOVE || a==RF_MEDIA_SEND_OBSERVATION) {
    if (i->history_epoch>RF_MEDIA_WIRE_BYTES) return 0;
    snprintf(extras,sizeof extras,",\"historyEpoch\":%" PRIu64,i->history_epoch);
  }
  if (a==RF_MEDIA_SEND_OBSERVATION) {
    const RFMediaObservation *o=&i->request.observation;
    if ((unsigned)o->kind>RF_MEDIA_OBS_COMPLETE || !uuid(i->wire_play_id) ||
        i->base_version>RF_MEDIA_WIRE_BYTES || o->position_ms<0 ||
        (uint64_t)o->position_ms>RF_MEDIA_WIRE_BYTES || o->duration_ms<-1 || o->duration_ms==0 ||
        o->duration_ms>(int64_t)RF_MEDIA_WIRE_BYTES || (o->duration_ms>0 && o->position_ms>o->duration_ms) ||
        (o->kind==RF_MEDIA_OBS_PLAYED && strcmp(i->id,i->wire_play_id))) return 0;
    const char *event=o->kind==RF_MEDIA_OBS_PLAYED ? "start" : o->kind==RF_MEDIA_OBS_COMPLETE ? "complete" : "progress";
    char duration[32]="null";
    if (o->duration_ms>0) snprintf(duration,sizeof duration,"%" PRId64,o->duration_ms);
    size_t n=strlen(extras);
    snprintf(extras+n,sizeof extras-n,",\"event\":\"%s\",\"playId\":\"%s\",\"baseVersion\":%" PRIu64
        ",\"positionMs\":%" PRId64 ",\"durationMs\":%s",event,i->wire_play_id,i->base_version,o->position_ms,duration);
  }
  int n=snprintf(body,4097,"{\"operationId\":\"%s\",\"action\":\"%s\",\"id\":%s%s}",i->id,controls[a].action,id,extras);
  return n>0 && n<=4096;
}

static int string_is(const cJSON *j, const char *value)
{
  return cJSON_IsString(j) && !strcmp(j->valuestring,value);
}

RFMediaResult rf_media_wire_send(const RFNoc *noc, const RFMediaIntent *i, RFMediaReceipt *receipt)
{
  char body[4097];
  if (!rf_media_wire_control(i,body)) return RF_MEDIA_INVALID;
  RFResponse response={0};
  int delivered=rf_noc_request_kind(noc,"/api/rec/control","rec-control",body,&response);
  RFMediaResult result=rf_media_wire_http(delivered,response.status);
  if (delivered && response.status==200) {
    unsigned a=(unsigned)i->request.action;
    cJSON *j=rf_media_wire_json(&response,4096);
#define FIELD(name) cJSON_GetObjectItemCaseSensitive(j,name)
    const cJSON *id=FIELD("id"), *job=FIELD("jobId"), *version=FIELD("viewVersion"),
      *epoch=FIELD("historyEpoch"), *outcome=FIELD("outcome");
    int view=a==RF_MEDIA_SEND_OBSERVATION, guard=view || a==RF_MEDIA_HISTORY_REMOVE || a==RF_MEDIA_HISTORY_CLEAR;
    int has_job=a==RF_MEDIA_ACQUIRE || a==RF_MEDIA_DEVICE_DOWNLOAD || (a>=RF_MEDIA_REC_PAUSE && a<=RF_MEDIA_REC_RETRY);
    RFMediaReceipt parsed={0};
    result=RF_MEDIA_CORRUPT; /* malformed success is uncertain, not a rejection */
    if (string_is(FIELD("operationId"),i->id) && string_is(FIELD("action"),controls[a].action) &&
        (controls[a].prefix ? string_is(id,target(&i->request)->id) : cJSON_IsNull(id)) &&
        (string_is(outcome,"accepted") || string_is(outcome,"unchanged") || (a==RF_MEDIA_REFRESH && string_is(outcome,"deferred"))) &&
        (cJSON_IsNull(job) || (has_job && cJSON_IsString(job) && rf_media_wire_id(job->valuestring,"rcj_"))) &&
        (view ? rf_media_wire_uint(version,&parsed.version) && parsed.version==i->base_version+1 : cJSON_IsNull(version)) &&
        (guard ? rf_media_wire_uint(epoch,&parsed.epoch) && parsed.epoch==i->history_epoch+(unsigned)!view : cJSON_IsNull(epoch))) {
      if (cJSON_IsString(job)) rf_media_wire_set_key(&parsed.job,job->valuestring);
      *receipt=parsed;
      result=RF_MEDIA_OK;
    }
#undef FIELD
    cJSON_Delete(j);
  }
  rf_noc_response_free(&response);
  return result;
}
// @relation(RF-SW-MEDIA-HELM-029, scope=range_end)
// @relation(RF-SW-MEDIA-HELM-007, scope=range_end)
