/* Included by media_worker.c. Only the fixed, authenticated NOC API is a
 * source of audio. Feed metadata can name an enclosure, never a URL here. */
#include "document_digest.h"

#define POD_CHUNK 196608u
#define POD_REPLY (4u*(POD_CHUNK/3u)+1024u)
#define POD_MAX (512u*1024u*1024u)
#define POD_STREAM_MAX (32u*1024u*1024u)

static int pod_key(const char *s)
{
  return s && strspn(s,"0123456789abcdef")==64 && s[64]==0;
}

static int pod_mime(const char *s)
{
  static const char *const types[]={"audio/mpeg","audio/mp3","audio/mp4","audio/aac","audio/ogg",
    "audio/opus","audio/wav","audio/x-wav","audio/flac","audio/x-flac","audio/x-m4a","audio/webm"};
  for (size_t i=0;s && i<sizeof types/sizeof *types;++i) if (!strcmp(s,types[i])) return 1;
  return 0;
}

static int pod_b64digit(unsigned char c)
{
  if (c>='A' && c<='Z') return c-'A';
  if (c>='a' && c<='z') return c-'a'+26;
  if (c>='0' && c<='9') return c-'0'+52;
  return c=='+' ? 62 : c=='/' ? 63 : -1;
}

static int pod_b64(const char *text,unsigned char *out,size_t n)
{
  if (!text || strlen(text)!=4*((n+2)/3)) return 0;
  while (n) {
    int a=pod_b64digit(text[0]), b=pod_b64digit(text[1]);
    if (a<0 || b<0) return 0;
    *out++=(unsigned char)((a<<2)|(b>>4));
    if (n==1) return !(b&15) && text[2]=='=' && text[3]=='=';
    int c=pod_b64digit(text[2]);
    if (c<0) return 0;
    *out++=(unsigned char)((b<<4)|(c>>2));
    if (n==2) return !(c&3) && text[3]=='=';
    int d=pod_b64digit(text[3]);
    if (d<0) return 0;
    *out++=(unsigned char)((c<<6)|d);
    text+=4; n-=3;
  }
  return 1;
}

static void pod_hash(char checkpoint[65],const unsigned char *data,size_t n,uint64_t start,int final)
{
  /* Use the same SHA-256 block transform as the document verifier. Only
   * full blocks are checkpointed; the wire chunk length is a multiple of 64. */
  (void)digest_matches;
  uint32_t h[]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
  if (start) for (size_t i=0;i<8;++i) {
    char word[9]={0}; memcpy(word,checkpoint+i*8,8);
    h[i]=(uint32_t)strtoul(word,NULL,16);
  }
  uint64_t bits=(start+n)*8;
  while (n>=64) { digest_block(h,data); data+=64; n-=64; }
  if (final) {
    unsigned char tail[128]={0};
    size_t end=n<56 ? 64 : 128;
    memcpy(tail,data,n); tail[n]=128;
    for (unsigned i=0;i<8;++i) tail[end-1-i]=(unsigned char)(bits>>(8*i));
    digest_block(h,tail);
    if (end==128) digest_block(h,tail+64);
  }
  for (size_t i=0;i<8;++i) snprintf(checkpoint+i*8,9,"%08x",(unsigned)h[i]);
}

static const char *pod_string(cJSON *j,const char *key)
{
  return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,key));
}

static int pod_equal(cJSON *j,const char *key,const char *value)
{
  const char *s=pod_string(j,key);
  return s && !strcmp(s,value);
}

static RFMediaResult pod_http(int delivered,long code)
{
  if (delivered && code==200) return RF_MEDIA_OK;
  return rf_media_wire_http(delivered,code);
}

typedef struct { char id[65],ref[65],token[37]; } PodSession;

typedef struct {
  char version[65],mime[128];
  uint64_t total;
  size_t size;
  unsigned char data[POD_CHUNK];
} PodChunk;

static RFMediaResult pod_chunk(RFMediaLane *lane,const char *id,const char *ref,
    const char *version,uint64_t offset,const PodSession *session,PodChunk *out,int *rejected)
{
  RFResponse response={0};
  char wire[480];
  int ok;
  if (session) {
    snprintf(wire,sizeof wire,"{\"id\":\"%s\",\"ref\":\"%s\",\"offset\":%" PRIu64
      ",\"length\":%u,\"version\":\"%s\",\"session\":\"%s\"}",
      id,ref,offset,POD_CHUNK,version,session->token);
    ok=rf_noc_request_kind(&lane->noc,"/api/rec/play","rec-play",wire,&response);
  } else {
    snprintf(wire,sizeof wire,"/api/rec/audio?id=%s&ref=%s&offset=%" PRIu64 "&length=%u&version=%s",
      id,ref,offset,POD_CHUNK,version);
    unsigned char *body=malloc(POD_REPLY+1u);
    if (!body) return RF_MEDIA_NOMEM;
    RFNocMediaResponse bounded={0};
    ok=rf_noc_media_get(&lane->noc,wire,NULL,NULL,body,POD_REPLY,&bounded,lane->cancelled,lane->context);
    if (ok && bounded.length<=POD_REPLY) {
      body[bounded.length]=0;
      response=(RFResponse){bounded.status,(char *)body,bounded.length};
    } else { free(body); ok=0; }
  }
  /* NOC uses 401 for credential failure. A 403 can reject a single intent. */
  *rejected=ok && response.status==401;
  RFMediaResult r=pod_http(ok,response.status);
  if (r==RF_MEDIA_OK) {
    r=RF_MEDIA_CORRUPT;
    cJSON *j=rf_media_wire_json(&response,POD_REPLY);
    if (j && pod_equal(j,"id",id) && pod_equal(j,"ref",ref)) {
      const char *v=pod_string(j,"version"), *mime=pod_string(j,"mime");
      double total=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"total"));
      double at=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"offset"));
      int fields=cJSON_GetArraySize(j);
      if (fields==3 && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j,"pending"))) r=RF_MEDIA_PENDING;
      if (fields==7 && at==(double)offset && total>(double)offset && total<=POD_MAX &&
          total==(double)(uint64_t)total && pod_key(v) && pod_mime(mime)) {
        out->total=(uint64_t)total;
        uint64_t left=out->total-offset;
        out->size=left<POD_CHUNK ? (size_t)left : POD_CHUNK;
        if (*version && strcmp(version,v)) r=RF_MEDIA_STALE;
        else if (pod_b64(pod_string(j,"data"),out->data,out->size)) {
          strcpy(out->version,v); strcpy(out->mime,mime); r=RF_MEDIA_OK;
        }
      }
    }
    cJSON_Delete(j);
  }
  rf_noc_response_free(&response);
  return r;
}

static RFMediaResult pod_release(RFMediaLane *lane,const PodSession *s,int *rejected)
{
  char wire[320];
  snprintf(wire,sizeof wire,"{\"id\":\"%s\",\"ref\":\"%s\",\"session\":\"%s\",\"release\":true}",
    s->id,s->ref,s->token);
  RFResponse response={0};
  int ok=rf_noc_request_kind(&lane->noc,"/api/rec/play","rec-play",wire,&response);
  if (rejected) *rejected=ok && response.status==401;
  RFMediaResult r=pod_http(ok,response.status);
  if (r==RF_MEDIA_OK) {
    cJSON *j=rf_media_wire_json(&response,1024);
    if (!j || cJSON_GetArraySize(j)!=4 || !pod_equal(j,"id",s->id) || !pod_equal(j,"ref",s->ref) ||
        !pod_equal(j,"session",s->token) || !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j,"released"))) r=RF_MEDIA_CORRUPT;
    cJSON_Delete(j);
  }
  rf_noc_response_free(&response);
  return r;
}
