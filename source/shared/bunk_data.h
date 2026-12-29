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
    p->bunk.meta=(BunkMeta){0};
    p->bunk.message="Data unavailable";
    p->bunk.hint=NULL;
    p->bunk.days=0;
    p->count=0;
    p->pressed=0;
    p->copy_result=NULL;
    p->copy_token=0;
  }
  bunk_purge_text(a);
  a->slide=0;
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

static int bunk_month_data(App *a,BunkView *v)
{
  v->monday=bunk_number(a,"SELECT coalesce((SELECT monday FROM bunk_week WHERE singleton=1),0)",NULL);
  if (v->monday<0) return 0;
  v->days=rf_date_grid(v->day,v->monday,v->grid);
  if (!v->days) return 0;
  char first[11],last[11];
  rf_date_format(v->grid[0],first);
  rf_date_format(v->grid[v->days-1],last);
  sqlite3_stmt *s=bunk_query(a,"SELECT DISTINCT c.id,color,first_day,last_day FROM bunk_occurrences o "
    "JOIN bunk_calendars c ON c.id=o.parent WHERE last_day>=?1 AND first_day<=?2 AND" BUNK_VISIBLE
    " ORDER BY c.id",first);
  if (!s) return 0;
  int rc=sqlite3_bind_text(s,2,last,-1,SQLITE_TRANSIENT);
  char previous[65]="";
  int seen[42]={0};
  if (rc==SQLITE_OK) while ((rc=sqlite3_step(s))==SQLITE_ROW) {
    const char *id=bunk_text(s,0);
    if (strcmp(previous,id)) {
      memset(seen,0,sizeof seen);
      sqlite3_snprintf(sizeof previous,previous,"%s",id);
    }
    RFCivil from=rf_date_parse(bunk_text(s,2)), to=rf_date_parse(bunk_text(s,3));
    for (int i=0;i<v->days;i++) {
      RFCivil d=v->grid[i];
      if (seen[i] || !bunk_covered(v,d) || rf_date_compare(d,from)<0 || rf_date_compare(d,to)>0) continue;
      seen[i]=1;
      if (v->dots[i]<4) v->colors[i][v->dots[i]++]=bunk_color(bunk_text(s,1),id);
    }
  }
  sqlite3_finalize(s);
  return rc==SQLITE_DONE;
}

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
  int exists=bunk_number(a,card ? "SELECT count(*) FROM bunk_contacts WHERE id=?1" :
    "SELECT count(*) FROM bunk_occurrences WHERE id=?1",p->thread);
  if (exists<0) return 0;
  if (!exists) { v->message=card ? "Contact no longer available" : "Occurrence no longer available"; return 1; }
  sqlite3_stmt *s=bunk_query(a,"SELECT ordinal,label,value FROM bunk_fields "
    "WHERE id=?1 AND value<>'' ORDER BY ordinal",p->thread);
  if (!s) return 0;
  BunkProbe probes[BUNK_PROBES]={0};
  int rc;
  while ((rc=sqlite3_step(s))==SQLITE_ROW) {
    int ordinal=sqlite3_column_int(s,0);
    const char *label=bunk_text(s,1);
    if (!bunk_wrap(v,probes,*label ? label : "Value",ordinal,1) ||
        !bunk_wrap(v,probes,bunk_text(s,2),ordinal,0)) break;
  }
  sqlite3_finalize(s);
  p->count=v->length;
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
    if (!bunk_month_data(a,v)) return 0;
    if (!bunk_covered(v,v->day)) { v->message="Outside synced dates"; return 1; }
    char day[11]; rf_date_format(v->day,day);
    p->count=bunk_number(a,"SELECT count(*)" BUNK_AGENDA,day);
    if (!p->count) v->message="No visible events";
  }
  return p->count>=0;
}

static BunkRow *bunk_at(BunkView *v,int row)
{
  return row>=v->first && row<v->first+v->n ? v->rows+row-v->first : NULL;
}

/* Uniform columns for the three list windows. Never retain sqlite pointers. */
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
  char day[11]; rf_date_format(v->day,day);
  const char *sql;
  if (v->panel==BUNK_SECTIONS) sql="SELECT count(*)," BUNK_INITIAL BUNK_GROUPS;
  else if (v->panel==BUNK_SOURCES) sql="SELECT c.id," BUNK_SOURCE ",color,"
    "NOT EXISTS(SELECT 1 FROM bunk_hidden WHERE id=c.id) FROM bunk_calendars c "
    "ORDER BY c.name COLLATE NOCASE,c.id LIMIT ?2 OFFSET ?3";
  else if (v->kind==LINK_CONTACTS) sql="SELECT p.id,p.name,b.name," BUNK_INITIAL
    " FROM bunk_contacts p JOIN bunk_books b ON b.id=p.parent" BUNK_NAMES " LIMIT ?2 OFFSET ?3";
  else sql="SELECT o.id,title," BUNK_SOURCE ",color,c.id,location,all_day,recurring,start_time,end_time,"
    "first_day,last_day" BUNK_AGENDA BUNK_ORDER " LIMIT ?2 OFFSET ?3";
  sqlite3_stmt *s=bunk_query(a,sql,v->panel==BUNK_SECTIONS ? NULL : day);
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
    if (v->kind==LINK_CONTACTS) {
      sqlite3_snprintf(sizeof r->section,r->section,"%s",bunk_text(s,3));
      continue;
    }
    r->color=bunk_color(bunk_text(s,3),bunk_text(s,4));
    sqlite3_snprintf(sizeof r->place,r->place,"%!.90s",bunk_text(s,5));
    r->recurring=sqlite3_column_int(s,7);
    if (sqlite3_column_int(s,6)) strcpy(r->time,"All day");
    else sqlite3_snprintf(sizeof r->time,r->time,"%s%s – %s%s",
      strcmp(bunk_text(s,10),day)<0 ? "← " : "",bunk_text(s,8),bunk_text(s,9),
      strcmp(bunk_text(s,11),day)>0 ? " →" : "");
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
  int row=bunk_position(a,v,p->thread);
  list->lv.pos=SDL_max(0,row)*bunk_height(v);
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
  int offline=a->sync.mess.state==RF_OFFLINE || a->sync.floor.state==RF_OFFLINE;
  v->hint=NULL;
  if (m.ready && (m.stale || m.failed)) v->hint=offline ? "Offline · Stale copy" : "Stale · Last synced copy";
  else if (m.ready && offline) v->hint="Offline · Synced copy";
  if (reload) {
    if (m.ready && v->valid && bunk_changed(m,v->meta)) {
      p->pressed=ELEM_NONE;
      if (v->panel==BUNK_MAIN && v->rows) {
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
    p->lv.pos=rf_scroll_clamp((int)p->lv.pos,list_height(a),bunk_height(v),(size_t)p->count);
  }
  if (v->locate && m.ready && v->length) bunk_locate(a,p);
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
