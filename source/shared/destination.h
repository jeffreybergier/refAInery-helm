#ifndef RF_DESTINATION_H
#define RF_DESTINATION_H
#include "session_model.h"
#include <string.h>

// @relation(RF-SW-HELM-018, scope=range_start, role=Implementation)
/* The browser owns the origin, mount point and fragment delimiter. Each
 * source ID is one segment, never a pre-escaped string or a path. */
enum { RF_URL_SIZE = 32 + 4 * RF_ID_SIZE };
typedef enum {
  LINK_HOME, LINK_MESS, LINK_CHATS, LINK_LINE, LINK_MESSAGES, LINK_ROOM, LINK_MESSAGE, LINK_THREAD, LINK_REPLY,
  LINK_MAIL, LINK_ACCOUNT, LINK_FOLDER, LINK_EMAIL, LINK_FLOOR, LINK_JOB, LINK_RUN,
  LINK_SESSION, LINK_STATS, LINK_CARD, LINK_REC, LINK_REC_SCOPE, LINK_ARTICLE,
  LINK_REC_NEWS, LINK_REC_YOUTUBE, LINK_REC_PLAYLIST, LINK_REC_VIDEO,
  LINK_REC_DOWNLOADS, LINK_REC_HISTORY, LINK_REC_NOW, LINK_REC_OCCURRENCE,
  LINK_REC_PODCASTS, LINK_REC_POD_SCOPE, LINK_REC_EPISODE, LINK_REC_POD_SETTINGS,
  LINK_BUNK, LINK_CONTACTS, LINK_CONTACT, LINK_CALENDAR, LINK_DAY, LINK_OCCURRENCE, LINK_COUNT
} RFDestination;
/* Fragment options are separate from source IDs. Zero means absent; each
 * nonzero value is one plus its model enum. Table order is canonical. */
typedef enum { RF_PARAM_SCOPE, RF_PARAM_TIER, RF_PARAM_ORDER, RF_PARAM_ERRORS, RF_PARAM_TAB, RF_PARAM_SORT, RF_PARAM_COUNT } RFRouteParam;
typedef struct { RFDestination kind; char id[3][RF_ID_SIZE]; unsigned params[RF_PARAM_COUNT]; char from_stats[65]; } RFRoute;
static const struct {
  RFRouteParam param;
  RFDestination first,last;
  unsigned value;
  const char *token;
} rf_options[]={
  {RF_PARAM_SCOPE,LINK_FLOOR,LINK_CARD,RF_SCOPE_PROGRESS+1,"scope=progress"},
  {RF_PARAM_SCOPE,LINK_FLOOR,LINK_CARD,RF_SCOPE_MANAGED+1,"scope=managed"},
  {RF_PARAM_SCOPE,LINK_FLOOR,LINK_CARD,RF_SCOPE_PI+1,"scope=pi"},
  {RF_PARAM_SCOPE,LINK_FLOOR,LINK_CARD,RF_SCOPE_ALL+1,"scope=all"},
  {RF_PARAM_TIER,LINK_JOB,LINK_CARD,1,"tier=1"},
  {RF_PARAM_TIER,LINK_JOB,LINK_CARD,2,"tier=2"},
  {RF_PARAM_TIER,LINK_JOB,LINK_CARD,3,"tier=3"},
  {RF_PARAM_TIER,LINK_JOB,LINK_CARD,4,"tier=4"},
  {RF_PARAM_ORDER,LINK_JOB,LINK_CARD,1,"order=oldest"},
  {RF_PARAM_ORDER,LINK_JOB,LINK_CARD,2,"order=newest"},
  {RF_PARAM_ERRORS,LINK_JOB,LINK_CARD,1,"errors=0"},
  {RF_PARAM_ERRORS,LINK_JOB,LINK_CARD,2,"errors=1"},
  {RF_PARAM_TAB,LINK_STATS,LINK_STATS,1,"tab=overview"},
  {RF_PARAM_TAB,LINK_STATS,LINK_STATS,2,"tab=usage"},
  {RF_PARAM_TAB,LINK_STATS,LINK_STATS,3,"tab=tools"},
  {RF_PARAM_TAB,LINK_STATS,LINK_STATS,4,"tab=agents"},
  {RF_PARAM_SORT,LINK_SESSION,LINK_CARD,1,"sort=cost"},
  {RF_PARAM_SORT,LINK_SESSION,LINK_CARD,2,"sort=tokens"},
  {RF_PARAM_SORT,LINK_SESSION,LINK_CARD,3,"sort=duration"},
  {RF_PARAM_SORT,LINK_SESSION,LINK_CARD,4,"sort=calls"},
  {RF_PARAM_SORT,LINK_SESSION,LINK_CARD,5,"sort=errors"},
  {RF_PARAM_SORT,LINK_SESSION,LINK_CARD,6,"sort=timeline"}
};
static const struct { const char *path; int count; } rf_paths[LINK_COUNT] = {
  {"/",0}, {"/mess",0}, {"/mess/chats",0}, {"/mess/line",0}, {"/mess/messages",0},
  {"/mess/chats",1}, {"/mess/chats",2},
  {"/mess/threads",2}, {"/mess/threads",3}, {"/mess/mail",0}, {"/mess/mail",1},
  {"/mess/mail",2}, {"/mess/mail",3}, {"/floor",0}, {"/floor/jobs",1},
  {"/floor/runs",1}, {"/floor/sessions",1}, {"/floor/sessions",1}, {"/floor/entries",3},
  {"/rec",0}, {"/rec/feeds",1}, {"/rec/items",1},
  {"/rec/news",0}, {"/rec/youtube",0}, {"/rec/youtube/playlists",2},
  {"/rec/media",2}, {"/rec/downloads",0}, {"/rec/history",0}, {"/rec/now-playing",0},
  {"/rec/youtube/occurrences",3},
  {"/rec/podcasts",0}, {"/rec/podcasts/feeds",1}, {"/rec/podcasts/items",1}, {"/rec/podcasts/settings",0},
  {"/bunk",0}, {"/bunk/contacts",0}, {"/bunk/contacts",1},
  {"/bunk/calendar",0}, {"/bunk/calendar",1}, {"/bunk/occurrences",1}
};

// @relation(RF-SW-MEDIA-HELM-006, scope=range_start, role=Implementation)
static inline int rf_route_media(RFDestination kind)
{
  return kind>=LINK_REC_YOUTUBE && kind<=LINK_REC_OCCURRENCE;
}

static inline int rf_route_media_object(RFDestination kind)
{
  return kind==LINK_REC_PLAYLIST || kind==LINK_REC_VIDEO || kind==LINK_REC_OCCURRENCE;
}

static inline int rf_route_media_id(const char *id,const char *prefix)
{
  size_t n=0;
  while (n<=128 && id[n]) ++n;
  return n>4 && n<=128 && !strncmp(id,prefix,4) &&
    strspn(id,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_")==n;
}

static inline int rf_route_media_valid(const RFRoute *r)
{
  if (!rf_route_media_object(r->kind)) return 1;
  return !strncmp(r->id[0],"rec",4) &&
    rf_route_media_id(r->id[1],r->kind==LINK_REC_VIDEO ? "ytv_" : "ytp_") &&
    (r->kind!=LINK_REC_OCCURRENCE || rf_route_media_id(r->id[2],"yte_"));
}
// @relation(RF-SW-MEDIA-HELM-006, scope=range_end)
// @relation(RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static inline int rf_rec_id(const char *id)
{
  return strspn(id,"0123456789abcdef")==64 && !id[64];
}

static inline int rf_route_podcast(RFDestination kind)
{
  return kind>=LINK_REC_PODCASTS && kind<=LINK_REC_POD_SETTINGS;
}

static inline int rf_podcast_builtin(const char *id)
{
  static const char *const ids[]={"up-next","in-progress","unplayed","downloaded","history","played","all"};
  for (size_t i=0;i<sizeof ids/sizeof *ids;++i) if (!strcmp(id,ids[i])) return 1;
  return 0;
}

static inline int rf_route_podcast_valid(const RFRoute *r)
{
  if (r->kind==LINK_REC_EPISODE) return rf_rec_id(r->id[0]);
  if (r->kind==LINK_REC_POD_SCOPE) return rf_rec_id(r->id[0]) || rf_podcast_builtin(r->id[0]);
  return 1;
}
// @relation(RF-SW-HELM-POD-001, scope=range_end)
// @relation(RF-SW-BUNK-UI, scope=range_start, role=Implementation)
static inline int rf_route_bunk_valid(const RFRoute *r)
{
  const char *s=r->id[0];
  if (r->kind==LINK_CONTACT || r->kind==LINK_OCCURRENCE) return rf_rec_id(s);
  /* Lexical check here; navigation validates the civil date with helm_date. */
  if (r->kind==LINK_DAY) {
    if (strlen(s)!=10) return 0;
    for (int i=0;i<10;i++) {
      if (i==4 || i==7) { if (s[i]!='-') return 0; }
      else if (s[i]<'0' || s[i]>'9') return 0;
    }
  }
  return 1;
}
// @relation(RF-SW-BUNK-UI, scope=range_end)
static const char route_alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

/* 0 invalid, 1 literal, 2 needs Base64url. A literal tilde is always
 * encoded so an ID cannot impersonate another ID's encoded spelling. */
static int route_encoding(const char *id)
{
  const unsigned char *s=(const unsigned char *)id;
  unsigned remaining=0, lo=128, hi=191;
  int encoding=1;
  if (!*s) return 0;
  for (size_t i=0;s[i];++i) {
    unsigned c=s[i];
    if (i>=RF_ID_SIZE-1 || c<32 || c==127) return 0;
    if (c!='.' && !strchr(route_alphabet,(int)c)) encoding=2;
    if (remaining) {
      if (c<lo || c>hi) return 0;
      --remaining; lo=128; hi=191;
    } else if (c>=128) {
      if (c<194 || c>244) return 0;
      remaining=c<224 ? 1 : c<240 ? 2 : 3;
      if (c==224) lo=160;
      if (c==237) hi=159;
      if (c==240) lo=144;
      if (c==244) hi=143;
    }
  }
  return remaining ? 0 : encoding;
}

static int route_segment(const char **cursor,char *out)
{
  const char *s=*cursor;
  int encoded=*s=='~';
  if (encoded) ++s;
  unsigned n=0, bits=0, acc=0;
  while (*s && *s!='/' && *s!='?') {
    if (n>=RF_ID_SIZE-1) return 0;
    if (!encoded) { out[n++]=*s++; continue; }
    const char *digit=strchr(route_alphabet,*s++);
    if (!digit) return 0;
    acc=(acc<<6) | (unsigned)(digit-route_alphabet);
    bits+=6;
    if (bits>=8) {
      bits-=8;
      unsigned byte=(acc>>bits)&255;
      if (!byte) return 0;
      out[n++]=(char)byte;
    }
  }
  /* No dangling sextet, nonzero padding bits or redundant encodings. */
  if (bits==6 || (acc & ((1u<<bits)-1))) return 0;
  out[n]=0;
  *cursor=s;
  return route_encoding(out)==1+encoded;
}

// @relation(RF-SW-HELM-039, scope=range_start, role=Implementation)
static inline int route_stats_valid(const RFRoute *r)
{
  unsigned tab=r->params[RF_PARAM_TAB],sort=r->params[RF_PARAM_SORT];
  if (*r->from_stats && ((r->kind!=LINK_SESSION && r->kind!=LINK_CARD) || !rf_rec_id(r->from_stats))) return 0;
  if (!sort) return 1;
  if (r->kind!=LINK_STATS) return *r->from_stats!=0;
  return tab==4 || (tab==3 && (sort==4 || sort==5));
}
static inline int route_options(const char *s,RFRoute *r)
{
  unsigned seen=0;
  while (*s) {
    ++s;
    size_t n=strcspn(s,"&"), key=strcspn(s,"=&");
    if (key>=n || s[key]!='=') return 0;
    if (key==9 && !strncmp(s,"fromStats=",10)) {
      if (*r->from_stats || n!=74) return 0;
      memcpy(r->from_stats,s+10,64);
      s+=n;
      continue;
    }
    RFRouteParam param=RF_PARAM_COUNT;
    for (size_t i=0;i<sizeof rf_options/sizeof *rf_options;++i) {
      const char *token=rf_options[i].token;
      if (r->kind<rf_options[i].first || r->kind>rf_options[i].last || strncmp(s,token,key+1)) continue;
      param=rf_options[i].param;
      if (n==strlen(token) && !memcmp(s,token,n)) { r->params[param]=rf_options[i].value; break; }
    }
    if (param==RF_PARAM_COUNT || (seen & (1u<<param)) || ((param==RF_PARAM_SCOPE || param>=RF_PARAM_TAB) && !r->params[param])) return 0;
    seen|=1u<<param;
    s+=n;
  }
  return 1;
}

static inline int rf_route_parse(const char *url,RFRoute *r)
{
  for (int k=0;k<LINK_COUNT;++k) {
    size_t len=strlen(rf_paths[k].path);
    if (strncmp(url,rf_paths[k].path,len)) continue;
    const char *s=url+len;
    memset(r,0,sizeof *r);
    r->kind=(RFDestination)k;
    int i=0;
    for (;i<rf_paths[k].count && *s=='/';++i) {
      ++s;
      if (!route_segment(&s,r->id[i])) return 0;
    }
    if (k==LINK_STATS) {
      if (strncmp(s,"/stats",6)) continue;
      s+=6;
    }
    if ((*s && *s!='?') || i!=rf_paths[k].count) continue;
    if (!route_options(s,r) || !route_stats_valid(r)) return 0;
    return rf_route_media_valid(r) && rf_route_podcast_valid(r) && rf_route_bunk_valid(r) &&
      (k!=LINK_CARD || (r->id[1][0]>='1' && r->id[1][0]<='4' && !r->id[1][1]));
  }
  return 0;
}

static inline int rf_route_format(const RFRoute *r,char out[RF_URL_SIZE])
{
  if ((unsigned)r->kind>=LINK_COUNT || !rf_route_media_valid(r) || !rf_route_podcast_valid(r) || !rf_route_bunk_valid(r)) return 0;
  const char *base=rf_paths[r->kind].path;
  size_t n=strlen(base);
  memcpy(out,base,n);
  for (int i=0;i<rf_paths[r->kind].count;++i) {
    const char *id=r->id[i];
    int encoding=route_encoding(id);
    if (!encoding) return 0;
    out[n++]='/';
    if (encoding==1) {
      size_t len=strlen(id);
      memcpy(out+n,id,len);
      n+=len;
      continue;
    }
    out[n++]='~';
    unsigned acc=0,bits=0;
    for (const unsigned char *s=(const unsigned char *)id;*s;++s) {
      acc=(acc<<8)|*s;
      bits+=8;
      while (bits>=6) {
        bits-=6;
        out[n++]=route_alphabet[(acc>>bits)&63];
      }
    }
    if (bits) out[n++]=route_alphabet[(acc<<(6-bits))&63];
  }
  if (!route_stats_valid(r)) return 0;
  if (r->kind==LINK_STATS) {
    if (n+6>=RF_URL_SIZE) return 0;
    memcpy(out+n,"/stats",6); n+=6;
  }
  size_t pending=0;
  for (int i=0;i<RF_PARAM_COUNT;++i) pending+=r->params[i]!=0;
  char separator='?';
  for (size_t i=0;pending && i<sizeof rf_options/sizeof *rf_options;++i) {
    if (r->params[rf_options[i].param]!=rf_options[i].value) continue;
    size_t len=strlen(rf_options[i].token);
    if (r->kind<rf_options[i].first || r->kind>rf_options[i].last || n+1+len>=RF_URL_SIZE) return 0;
    out[n++]=separator;
    memcpy(out+n,rf_options[i].token,len);
    n+=len;
    separator='&';
    --pending;
  }
  if (*r->from_stats) {
    if (n+75>=RF_URL_SIZE) return 0;
    out[n++]=separator;
    memcpy(out+n,"fromStats=",10); n+=10;
    memcpy(out+n,r->from_stats,64); n+=64;
  }
  out[n]=0;
  return !pending;
}
// @relation(RF-SW-HELM-039, scope=range_end)
// @relation(RF-SW-HELM-018, scope=range_end)
#endif
