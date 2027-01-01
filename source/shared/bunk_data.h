#ifndef RF_BUNK_DATA_H
#define RF_BUNK_DATA_H
// @relation(RF-SW-BUNK-UI, scope=range_start, role=Implementation)
/* The worker owns the replica. The only writes here are local presentation
 * choices in the current profile DB. Keep the metadata cursor open while
 * preparing a view so all its SELECTs see one published SQLite snapshot. */
static sqlite3_stmt *bunk_query(App *a,const char *sql,const char *arg)
{
  sqlite3_stmt *s=NULL;
  if (sqlite3_prepare_v2(a->store.db,sql,-1,&s,NULL)!=SQLITE_OK) return NULL;
  if (arg && sqlite3_bind_text(s,1,arg,-1,SQLITE_TRANSIENT)!=SQLITE_OK) {
    sqlite3_finalize(s); return NULL;
  }
  return s;
}

static const char *bunk_text(sqlite3_stmt *s,int i)
{
  const char *str=(const char *)sqlite3_column_text(s,i);
  return str ? str : "";
}

static int bunk_number(App *a,const char *sql,const char *arg)
{
  sqlite3_stmt *s=bunk_query(a,sql,arg);
  int n=s && sqlite3_step(s)==SQLITE_ROW ? sqlite3_column_int(s,0) : -1;
  sqlite3_finalize(s);
  return n;
}

static int bunk_denied(App *a)
{
  /* Generic module states conflate session loss with resource-only 403s. */
  return !a->networked || !rf_noc_bunk_eligible(a->noc) || rf_noc_bunk_revoked(a->noc);
}

static sqlite3_stmt *bunk_snapshot(App *a,BunkMeta *m)
{
  *m=(BunkMeta){.failed=1};
  if (bunk_denied(a)) {
    m->denied=1; return NULL;
  }
  sqlite3_stmt *s=bunk_query(a,"SELECT ready,stale,failed,first_day,last_day,revision FROM bunk_meta",NULL);
  if (!s || sqlite3_step(s)!=SQLITE_ROW) { sqlite3_finalize(s); return NULL; }
  m->ready=sqlite3_column_int(s,0)==1;
  m->stale=sqlite3_column_int(s,1);
  m->failed=sqlite3_column_int(s,2);
  m->first=rf_date_parse(bunk_text(s,3));
  m->last=rf_date_parse(bunk_text(s,4));
  m->revision=sqlite3_column_int64(s,5);
  if (m->ready && (!m->first.year || rf_date_compare(m->first,m->last)>0)) {
    m->ready=0; m->failed=1;
  }
  return s;
}

static int bunk_changed(BunkMeta a,BunkMeta b)
{
  return a.ready!=b.ready || a.denied!=b.denied || a.failed!=b.failed || a.stale!=b.stale ||
    a.revision!=b.revision || rf_date_compare(a.first,b.first) || rf_date_compare(a.last,b.last);
}

/* The shared text atlas retains cache keys as well as GPU textures. */
static void bunk_purge_text(App *a)
{
  rf_ui_purge(&a->ui);
  memset(a->ui.cache,0,sizeof a->ui.cache);
}

static void bunk_erase(App *a)
{
  for (int i=WORKSPACE_DEPTH;i<=a->leaf;i++) {
    Pane *p=a->panes+i;
    if (p->module!=RF_BUNK) continue;
    bunk_clear(&p->bunk);
    p->bunk.agenda=(BunkAgenda){0};
    p->bunk.selected[0]=0;
    p->lv.last_anchor=p->lv.measured=0;
    p->bunk.meta=(BunkMeta){0};
    p->bunk.message="Data unavailable";
    p->bunk.days=0;
    p->count=0;
    p->pressed=0;
    p->copy_result=NULL;
    p->copy_token=0;
  }
  bunk_purge_text(a);
  cancel_navigation_motion(a);
  a->dirty=1;
}

/* Unlike background list refresh, revocation cannot wait for fling/drag.
 * Leave the cursor with the caller so paint preparation uses this same
 * publication; input and clipboard operations still take fresh snapshots. */
static sqlite3_stmt *bunk_poll(App *a,BunkMeta *meta)
{
  sqlite3_stmt *snapshot=bunk_snapshot(a,meta);
  BunkMeta now=*meta;
  RFCivil today=rf_date_today();
  for (int i=WORKSPACE_DEPTH;i<=a->leaf;i++) {
    BunkView *v=&a->panes[i].bunk;
    /* A pending re-layout can mark a populated view invalid without freeing it. */
    if (!now.ready && v->meta.ready) { bunk_erase(a); break; }
    if (!v->valid) continue;
    if (bunk_changed(v->meta,now)) {
      a->panes[i].pressed=ELEM_NONE;
      /* Don't spin on a hidden, unprepared ancestor. */
      if (a->multi || i==a->leaf) a->dirty=1;
    }
    if ((a->multi || i==a->leaf) && rf_date_compare(today,v->today)) a->dirty=1;
  }
  return snapshot;
}

static SDL_Color bunk_color(const char *s,const char *id)
{
  static const SDL_Color fallback[]={
    {60,156,202,255},{192,98,135,255},{46,168,126,255},{164,123,208,255},{207,142,45,255}
  };
  if (s[0]=='#' && strlen(s)==7 && strspn(s+1,"0123456789abcdefABCDEF")==6) {
    unsigned rgb=(unsigned)strtoul(s+1,NULL,16);
    return (SDL_Color){rgb>>16,(rgb>>8)&255,rgb&255,255};
  }
  unsigned hash=0;
  while (*id) hash=hash*31u+(unsigned char)*id++;
  return fallback[hash%SDL_arraysize(fallback)];
}

static int bunk_covered(const BunkView *v,RFCivil d)
{
  return rf_date_compare(d,v->meta.first)>=0 && rf_date_compare(d,v->meta.last)<=0;
}

#define BUNK_VISIBLE " NOT EXISTS(SELECT 1 FROM bunk_hidden h WHERE h.id=o.parent)"
#define BUNK_AGENDA " FROM bunk_occurrences o JOIN bunk_calendars c ON c.id=o.parent " \
  "WHERE first_day<=?1 AND last_day>=?1 AND" BUNK_VISIBLE
#define BUNK_ORDER " ORDER BY all_day DESC,start,o.id"
#define BUNK_NAMES " ORDER BY mine DESC,sort COLLATE NOCASE,p.id"
#define BUNK_INITIAL "CASE WHEN mine THEN 'My Card' ELSE upper(substr(sort,1,1)) END"
#define BUNK_GROUPS " FROM bunk_contacts GROUP BY mine," BUNK_INITIAL " ORDER BY mine DESC,2 COLLATE NOCASE"
#define BUNK_SOURCE "CASE WHEN EXISTS(SELECT 1 FROM bunk_calendars z WHERE z.name=c.name AND z.id<>c.id)" \
  " THEN printf('%d · %s',(SELECT count(*) FROM bunk_calendars z WHERE z.name=c.name AND z.id<=c.id),c.name)" \
  " ELSE c.name END"

#include "bunk_agenda.h"

static int bunk_line(BunkView *v,const char *text,size_t n,int ordinal,int label)
{
  if (v->length==v->capacity) {
    int cap=v->capacity ? v->capacity*2 : 32;
    BunkLine *more=realloc(v->lines,(size_t)cap*sizeof *more);
    if (!more) return 0;
    v->lines=more; v->capacity=cap;
  }
  char *copy=malloc(n+1);
  if (!copy) return 0;
  memcpy(copy,text,n); copy[n]=0;
  v->lines[v->length++]=(BunkLine){copy,ordinal,label};
  return 1;
}

/* Repeated prefixes are common in labels and structured values. Memoize
 * exact probes only within this card load; keep the same grapheme breaks
 * and shaping decisions, including for non-monotonic shaped widths. */
#define BUNK_PROBES 64
#define BUNK_PROBE_BYTES 128
typedef struct {
  char text[BUNK_PROBE_BYTES];
  size_t length;
  int label, width;
} BunkProbe;

static int bunk_measure(BunkProbe *probes,char *text,size_t length,int label)
{
  text[length]=0;
  int size=label ? 14 : 16;
  if (length>=BUNK_PROBE_BYTES) return rf_text_measure(text,size,label);
  unsigned hash=(2166136261u^(unsigned)label)*16777619u;
  for (size_t i=0;i<length;i++) hash=(hash^(unsigned char)text[i])*16777619u;
  BunkProbe *p=probes+(hash^(hash>>16))%BUNK_PROBES;
  if (p->length==length && p->label==label && !memcmp(p->text,text,length)) return p->width;
  memcpy(p->text,text,length);
  p->length=length;
  p->label=label;
  return p->width=rf_text_measure(text,size,label);
}

/* Bound each shaping request, including a paragraph without whitespace.
 * Split only at grapheme boundaries, keeping explicit blank lines. */
static int bunk_wrap(BunkView *v,BunkProbe *probes,const char *text,int ordinal,int label)
{
  size_t left=strlen(text);
  int width=v->width-40-(label && v->kind==LINK_CONTACT ? 64 : 0);
  while (left) {
    size_t ends[129]={0},n=0;
    char buf[1024];
    while (n<128 && ends[n]<left) {
      size_t i=ends[n];
      if (text[i]=='\n' || text[i]=='\r') break;
      size_t len=text_cluster(text+i,left-i);
      if (!len || i+len>=sizeof buf) break;
      ends[++n]=i+len;
    }
    size_t lo=0,hi=n;
    while (lo<hi) {
      size_t mid=(lo+hi+1)/2;
      memcpy(buf,text,ends[mid]);
      if (bunk_measure(probes,buf,ends[mid],label)<=width) lo=mid;
      else hi=mid-1;
    }
    size_t used=ends[lo];
    if (!used && *text!='\n' && *text!='\r') used=text_cluster(text,left);
    if (!bunk_line(v,text,used,ordinal,label)) return 0;
    if (used<left && text[used]=='\r') ++used;
    if (used<left && text[used]=='\n') ++used;
    if (!used) return 0;
    text+=used; left-=used;
  }
  return 1;
}

static int bunk_fields(App *a,Pane *p)
{
  BunkView *v=&p->bunk;
  int card=v->kind==LINK_CONTACT;
  sqlite3_stmt *s=bunk_query(a,card ? "SELECT name FROM bunk_contacts WHERE id=?1" :
    "SELECT title,first_day FROM bunk_occurrences WHERE id=?1",p->thread);
  if (!s) return 0;
  int found=sqlite3_step(s);
  if (found==SQLITE_ROW) {
    heading_copy(v->title,bunk_text(s,0));
    if (!card) sqlite3_snprintf(sizeof v->date,v->date,"%s",bunk_text(s,1));
  }
  sqlite3_finalize(s);
  if (found!=SQLITE_ROW) {
    v->message=card ? "Contact no longer available" : "Event no longer available";
    return found==SQLITE_DONE;
  }
  int rank=*v->title ? 0 : 4;
  s=bunk_query(a,"SELECT ordinal,label,value FROM bunk_fields "
    "WHERE id=?1 AND value<>'' ORDER BY ordinal",p->thread);
  if (!s) return 0;
  BunkProbe probes[BUNK_PROBES]={0};
  int rc;
  while ((rc=sqlite3_step(s))==SQLITE_ROW) {
    int ordinal=sqlite3_column_int(s,0);
    const char *label=bunk_text(s,1);
    if (card && rank) {
      int candidate=!SDL_strcasecmp(label,"Organization") ? 1 :
        !SDL_strcasecmp(label,"Email") ? 2 : !SDL_strcasecmp(label,"Phone") ? 3 : 4;
      if (candidate<rank) {
        rank=candidate;
        heading_copy(v->title,bunk_text(s,2));
      }
    }
    if (!bunk_wrap(v,probes,*label ? label : "Value",ordinal,1) ||
        !bunk_wrap(v,probes,bunk_text(s,2),ordinal,0)) break;
  }
  sqlite3_finalize(s);
  p->count=v->length;
  if (!*v->title) strcpy(v->title,card ? "Unnamed Contact" : "Untitled Event");
  if (!p->count) v->message="No details available";
  return rc==SQLITE_DONE;
}

static int bunk_count(App *a,Pane *p)
{
  BunkView *v=&p->bunk;
  if (bunk_detail(v)) return bunk_fields(a,p);
  if (v->panel==BUNK_MONTHS) { p->count=12; return 1; }
  if (v->panel==BUNK_SECTIONS) {
    p->count=bunk_number(a,"SELECT count(*) FROM (SELECT count(*)," BUNK_INITIAL BUNK_GROUPS ")",NULL);
  } else if (v->panel==BUNK_SOURCES) {
    p->count=bunk_number(a,"SELECT count(*) FROM bunk_calendars",NULL);
    if (!p->count) v->message="No calendars";
  } else if (v->kind==LINK_CONTACTS) {
    p->count=bunk_number(a,"SELECT count(*) FROM bunk_contacts",NULL);
    if (!p->count) v->message="No contacts";
  } else {
    return bunk_index(a,v);
  }
  return p->count>=0;
}

static BunkRow *bunk_at(BunkView *v,int row)
{
  return row>=v->first && row<v->first+v->n ? v->rows+row-v->first : NULL;
}

/* Reuse one prepared query for the visible slices of adjacent sections. */
static int bunk_events(App *a,BunkView *v,int end)
{
  sqlite3_stmt *s=bunk_query(a,"SELECT o.id,title," BUNK_SOURCE ",color,c.id,location,all_day,recurring,"
    "start_time,end_time,first_day,last_day" BUNK_AGENDA BUNK_ORDER " LIMIT ?2 OFFSET ?3",NULL);
  if (!s) return 0;
  while (v->first+v->n<end) {
    int row=v->first+v->n,index=bunk_section(&v->agenda,row);
    BunkDate *d=&v->agenda.dates[index];
    RFCivil date=rf_date_add_days(v->meta.first,index);
    if (!d->count) {
      v->rows[v->n++]=(BunkRow){.date=date};
      continue;
    }
    char day[11]; rf_date_format(date,day);
    int n=SDL_min(d->first+d->count,end)-row;
    sqlite3_reset(s);
    if (sqlite3_bind_text(s,1,day,-1,SQLITE_TRANSIENT)!=SQLITE_OK ||
        sqlite3_bind_int(s,2,n)!=SQLITE_OK || sqlite3_bind_int(s,3,row-d->first)!=SQLITE_OK) break;
    for (int i=0;i<n;i++) {
      if (sqlite3_step(s)!=SQLITE_ROW) { sqlite3_finalize(s); return 0; }
      BunkRow *r=&v->rows[v->n++];
      *r=(BunkRow){.date=date,.recurring=sqlite3_column_int(s,7)};
      sqlite3_snprintf(sizeof r->id,r->id,"%s",bunk_text(s,0));
      sqlite3_snprintf(sizeof r->title,r->title,"%!.90s",bunk_text(s,1));
      sqlite3_snprintf(sizeof r->sub,r->sub,"%!.90s",bunk_text(s,2));
      r->color=bunk_color(bunk_text(s,3),bunk_text(s,4));
      sqlite3_snprintf(sizeof r->place,r->place,"%!.90s",bunk_text(s,5));
      if (sqlite3_column_int(s,6)) strcpy(r->time,"All day");
      else sqlite3_snprintf(sizeof r->time,r->time,"%s%s – %s%s",
        strcmp(bunk_text(s,10),day)<0 ? "← " : "",bunk_text(s,8),bunk_text(s,9),
        strcmp(bunk_text(s,11),day)>0 ? " →" : "");
    }
  }
  sqlite3_finalize(s);
  return v->first+v->n==end;
}

/* Never retain sqlite pointers. */
static int bunk_window(App *a,Pane *p)
{
  BunkView *v=&p->bunk;
  if (!p->count || bunk_detail(v) || v->panel==BUNK_MONTHS) return 1;
  RFRange range=rf_list_range(&p->lv,list_height(a),bunk_height(v),(size_t)p->count);
  if ((int)range.first>=v->first && (int)range.end<=v->first+v->n) return 1;
  v->first=SDL_max(0,(int)range.first-6);
  v->n=0;
  if (!v->rows) v->rows=calloc(WIN_ROWS,sizeof *v->rows);
  if (!v->rows) return 0;
  if (bunk_agenda(v)) return bunk_events(a,v,SDL_min(v->first+WIN_ROWS,
    SDL_min((int)p->count,(int)range.end+12)));
  const char *sql;
  if (v->panel==BUNK_SECTIONS) sql="SELECT count(*)," BUNK_INITIAL BUNK_GROUPS;
  else if (v->panel==BUNK_SOURCES) sql="SELECT c.id," BUNK_SOURCE ",color,"
    "NOT EXISTS(SELECT 1 FROM bunk_hidden WHERE id=c.id) FROM bunk_calendars c "
    "ORDER BY c.name COLLATE NOCASE,c.id LIMIT ?2 OFFSET ?3";
  else sql="SELECT p.id,p.name,b.name," BUNK_INITIAL
    " FROM bunk_contacts p JOIN bunk_books b ON b.id=p.parent" BUNK_NAMES " LIMIT ?2 OFFSET ?3";
  sqlite3_stmt *s=bunk_query(a,sql,NULL);
  if (!s) return 0;
  if (v->panel!=BUNK_SECTIONS) {
    sqlite3_bind_int(s,2,WIN_ROWS); sqlite3_bind_int(s,3,v->first);
  }
  int rc,jump=0,skip=v->first;
  while ((rc=sqlite3_step(s))==SQLITE_ROW) {
    if (v->panel==BUNK_SECTIONS && skip-->0) { jump+=sqlite3_column_int(s,0); continue; }
    if (v->n>=WIN_ROWS) break;
    BunkRow *r=v->rows+v->n++;
    *r=(BunkRow){0};
    sqlite3_snprintf(sizeof r->title,r->title,"%!.90s",bunk_text(s,1));
    if (v->panel==BUNK_SECTIONS) {
      r->jump=jump; jump+=sqlite3_column_int(s,0);
      continue;
    }
    sqlite3_snprintf(sizeof r->id,r->id,"%s",bunk_text(s,0));
    if (v->panel==BUNK_SOURCES) {
      r->color=bunk_color(bunk_text(s,2),r->id);
      r->visible=sqlite3_column_int(s,3);
      continue;
    }
    sqlite3_snprintf(sizeof r->sub,r->sub,"%!.90s",bunk_text(s,2));
    sqlite3_snprintf(sizeof r->section,r->section,"%s",bunk_text(s,3));
  }
  sqlite3_finalize(s);
  return (rc==SQLITE_DONE || (rc==SQLITE_ROW && v->n==WIN_ROWS)) &&
    v->n==SDL_min(WIN_ROWS,p->count-v->first);
}

static int bunk_position(App *a,const BunkView *v,const char *id)
{
  if (v->kind==LINK_CONTACTS)
    return bunk_number(a,"SELECT CASE WHEN EXISTS(SELECT 1 FROM bunk_contacts WHERE id=?1) "
      "THEN count(*) ELSE -1 END FROM bunk_contacts p,bunk_contacts t WHERE t.id=?1 AND "
      "(p.mine>t.mine OR (p.mine=t.mine AND (p.sort COLLATE NOCASE<t.sort OR "
      "(p.sort COLLATE NOCASE=t.sort AND p.id<t.id))))",id);
  char day[11]; rf_date_format(v->day,day);
  sqlite3_stmt *s=bunk_query(a,"SELECT o.id" BUNK_AGENDA BUNK_ORDER,day);
  int row=-1,i=0;
  while (s && sqlite3_step(s)==SQLITE_ROW) {
    if (!strcmp(bunk_text(s,0),id)) { row=i; break; }
    ++i;
  }
  sqlite3_finalize(s);
  return row;
}

/* Reconstruct the parent of a deep link, even if the replica arrived
 * after navigation. Never override the scroll position of a normal push. */
static void bunk_locate(App *a,Pane *p)
{
  Pane *list=a->panes+WORKSPACE_DEPTH;
  BunkView *v=&list->bunk;
  if (p->bunk.kind==LINK_OCCURRENCE) {
    sqlite3_stmt *s=bunk_query(a,"SELECT first_day FROM bunk_occurrences WHERE id=?1",p->thread);
    if (s && sqlite3_step(s)==SQLITE_ROW) {
      RFCivil day=rf_date_parse(bunk_text(s,0));
      v->day=rf_date_compare(day,p->bunk.meta.first)<0 ? p->bunk.meta.first : day;
    }
    sqlite3_finalize(s);
  }
  if (v->kind==LINK_DAY) {
    strcpy(v->agenda.anchor,p->thread);
    v->agenda.inset=0;
    v->agenda.selected=v->day;
  } else {
    int row=bunk_position(a,v,p->thread);
    list->lv.pos=SDL_max(0,row)*bunk_height(v);
  }
  v->valid=0;
  p->bunk.locate=0;
}

static void bunk_prepare_observed(App *a,BunkMeta m)
{
  Pane *p=a->pane;
  BunkView *v=&p->bunk;
  if (v->kind==LINK_BUNK) { p->count=2; return; }
  if (!m.ready && v->meta.ready) bunk_erase(a);
  int reload=!v->valid || bunk_changed(m,v->meta) || v->width!=a->width;
  v->today=rf_date_today();
  if (reload) {
    if (m.ready && v->valid && bunk_changed(m,v->meta)) {
      p->pressed=ELEM_NONE;
      if (v->kind==LINK_CONTACTS && v->panel==BUNK_MAIN && v->rows) {
        int height=bunk_height(v), old=(int)p->lv.pos/height;
        BunkRow *anchor=bunk_at(v,old);
        if (anchor) {
          int row=bunk_position(a,v,anchor->id);
          if (row>=0) p->lv.pos+=(row-old)*height;
        }
      }
    }
    bunk_clear(v);
    p->count=0;
    v->meta=m; v->width=a->width;
    v->message=NULL;
    if (!m.ready) {
      v->days=0;
      v->message=m.denied ? "Access denied" : m.failed ? "Data unavailable" : "Loading…";
    } else if (!bunk_count(a,p)) goto error;
    v->valid=1;
    if (!bunk_agenda(v))
      p->lv.pos=rf_scroll_clamp((int)p->lv.pos,list_height(a),bunk_height(v),(size_t)p->count);
  }
  if (v->locate && m.ready && v->length) bunk_locate(a,p);
  if (m.ready && bunk_agenda(v)) {
    BunkAgenda *g=&v->agenda;
    if ((reload || g->seek || g->height!=a->height) && !bunk_seek(a,p,reload)) goto error;
    if (!bunk_follow(a,p) || !bunk_window(a,p)) goto error;
    if (!g->moving && p->count) {
      int row=SDL_min(p->count-1,rf_list_index(&p->lv,(int)p->lv.pos,bunk_height(v)));
      BunkRow *r=bunk_at(v,row);
      if (r) strcpy(g->anchor,r->id);
    }
    return;
  }
  if (bunk_window(a,p)) return;
error:
  bunk_clear(v);
  p->count=0;
  v->message="Data unavailable";
}

static void bunk_prepare(App *a)
{
  BunkMeta m={0};
  sqlite3_stmt *snapshot=a->pane->bunk.kind==LINK_BUNK ? NULL : bunk_snapshot(a,&m);
  bunk_prepare_observed(a,m);
  sqlite3_finalize(snapshot);
}

/* Sample readiness even when idle, and use one coherent read for every
 * visible BUNK pane. No cursor survives into input, navigation or paint. */
static void bunk_frame(App *a)
{
  BunkMeta m;
  sqlite3_stmt *snapshot=bunk_poll(a,&m);
  if (a->dirty && !a->background) {
    for (int i=a->leaf;i>=LIST;--i) {
      if (i!=a->leaf && !a->multi) continue;
      int x=pane_x(a,i);
      if (x+a->width<=0 || x>=a->viewport_w) continue;
      a->pane=a->panes+i;
      bunk_prepare_observed(a,m);
    }
  }
  a->pane=a->panes+a->leaf;
  sqlite3_finalize(snapshot);
}
// @relation(RF-SW-BUNK-UI, scope=range_end)
#endif
