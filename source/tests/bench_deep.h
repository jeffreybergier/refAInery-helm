/* Post-present probes of the actual draw ranges and the prepared content
 * the renderer consumes. No SQL, eager layout, readback or forced redraws. */
enum { DEEP_TABLE=1, DEEP_CODE=2, DEEP_HEAD=4, DEEP_TAIL=8, DEEP_ENDPOINTS=12 };
enum { DEEP_STROKE_MS=200, DEEP_MAX_STROKES=40, DEEP_MIN_ROWS=12 };

#include "bench_list_viewport.h"

static BenchViewport deep_episode_list(const App *app, const char *scope, int expected)
{
  const Pane *p=app->pane;
#ifdef RF_BENCH_LARGE
  int queue=!strcmp(scope,"up-next");
#endif
  if (p->module!=RF_REC || p->workspace!=REC_ITEMS || !p->rec.podcast || strcmp(p->thread,scope))
    return (BenchViewport){.missing=1,.wrong=1};
  BenchViewport v=deep_list_rows(app);
  v.window=p->rec.first;
  v.missing |= p->count!=expected;
  for (int i=v.first;i<v.end;++i) {
    int slot=i-p->rec.first;
    if (slot<0 || slot>=p->rec.n || !*p->rec.rows[slot].id || !*p->rec.rows[slot].title) {
      v.missing=1;
      continue;
    }
    char id[65], title[192];
#ifdef RF_BENCH_LARGE
    /* All sorts newest first, then ascending ID within each date. */
    int episode=queue ? 2*i+1 : LARGE_ACTIVE-4*(i/4+1)+i%4+1;
    snprintf(id,sizeof id,"%064x",LARGE_EP_BASE+(unsigned)episode);
    snprintf(title,sizeof title,"Synthetic episode %04d: Test broadcast%s",episode,episode%5 ? "" : LARGE_EP_SUFFIX);
#else
    snprintf(id,sizeof id,"%064x",1001u+(unsigned)i);
    snprintf(title,sizeof title,"Synthetic episode %04d: Test broadcast",i+1);
#endif
    const RFRecRow *row=&p->rec.rows[slot];
    v.wrong |= strcmp(id,row->id)!=0 || strcmp(title,row->title)!=0;
  }
  return v;
}

#ifdef RF_BENCH_LARGE
static BenchViewport deep_queue(const App *app)
{
  return deep_episode_list(app,"up-next",LARGE_QUEUE);
}
static BenchViewport deep_all(const App *app)
{
  return deep_episode_list(app,"all",LARGE_ACTIVE);
}
#else
static BenchViewport deep_episodes(const App *app)
{
  return deep_episode_list(app,"up-next",BENCH_EPISODES);
}
#endif

static BenchViewport deep_playlist(const App *app)
{
  const Pane *p=app->pane;
  const RFMediaPane *playlist=p->media;
  if (!bench_rec_route(p,REC_MEDIA,LINK_REC_PLAYLIST) || !playlist || strcmp(playlist->key.id,BENCH_PLAYLIST))
    return (BenchViewport){.missing=1,.wrong=1};
  BenchViewport v=deep_list_rows(app);
  v.window=playlist->first;
  v.missing |= p->count!=BENCH_VIDEOS;
  for (int i=v.first;i<v.end;++i) {
    int slot=i-playlist->first;
    if (slot<0 || slot>=playlist->loaded || !*playlist->videos[slot].occurrence.id ||
        !*playlist->videos[slot].label.title) {
      v.missing=1;
      continue;
    }
    char id[32], item[32], title[192];
    snprintf(id,sizeof id,"yte_bench_%03d",i);
    snprintf(item,sizeof item,"ytv_bench_%03d",i);
#ifdef RF_BENCH_LARGE
    bench_large_title(title,sizeof title,i);
#else
    snprintf(title,sizeof title,"Synthetic video %03d: Observatory camera",i);
#endif
    const RFMediaVideo *row=&playlist->videos[slot];
    v.wrong |= strcmp(id,row->occurrence.id)!=0 || strcmp(item,row->label.item.id)!=0 ||
      row->ordinal!=(uint64_t)i || strcmp(title,row->label.title)!=0;
  }
  return v;
}

static BenchViewport deep_goals(const App *app)
{
  const Pane *p=app->pane;
  if (!sessions_mode(app) || p->q.scope!=RF_SCOPE_MANAGED) return (BenchViewport){.missing=1,.wrong=1};
  BenchViewport v=deep_list_rows(app);
  /* The goal catalog is materialized, not paged. Do not invent refills. */
  v.missing |= p->count!=BENCH_GOALS || p->smodel.count!=BENCH_GOALS;
  for (int i=v.first;i<v.end;++i) {
    if ((size_t)i>=p->smodel.count || !p->smodel.units) { v.missing=1; continue; }
    const RFUnit *row=&p->smodel.units[i];
    char id[32], root[32], title[64];
    snprintf(id,sizeof id,"request-bench-%04d",i);
    snprintf(root,sizeof root,"bench-root-%04d",i);
    snprintf(title,sizeof title,"Synthetic goal %04d: Review field samples",i);
    if (!*row->key || !*row->title) { v.missing=1; continue; }
    v.wrong |= !row->has_session || strcmp(row->key,i ? id : BENCH_GOAL)!=0 ||
      strcmp(row->session_key,i ? root : BENCH_ROOT)!=0 ||
      strcmp(row->title,i ? title : "Basalt observatory field survey")!=0;
  }
  return v;
}

static BenchViewport deep_chat(const App *app)
{
  const Pane *p=app->pane;
  if (p->module!=RF_FLOOR || p->screen!=DETAIL || !p->session_detail || !p->session_managed ||
      p->request_only || strcmp(p->thread,BENCH_ROOT) || strcmp(p->request_id,BENCH_GOAL) || p->tier!=2)
    return (BenchViewport){.missing=1,.wrong=1};
  BenchViewport v=deep_list_rows(app);
  /* Storage is newest first; use the window's high row in display order
   * so a refill's sign is comparable across the three paged surfaces. */
  v.window=(int)p->count-1-p->win_first;
  v.missing |= p->count!=BENCH_MESSAGES;
  for (int i=v.first;i<v.end;++i) {
    int slot=(int)p->count-1-i-p->win_first;
    if (slot<0 || slot>=p->win_n || i<p->lv.first || i>=p->lv.first+p->lv.measured) {
      v.missing=1;
      continue;
    }
    const RFEntry *entry=&p->win_entries[slot];
    const RFMarkdown *doc=&p->documents[slot];
    const char *body=rf_md_copy(doc,0);
    /* A clipped final report intentionally disables copying. Verify its
     * actual painted heading and source instead of treating it as blank.
     * The separate full-reader leg still checks the tail and table/code. */
    if (i==BENCH_MESSAGES-1 && doc->incomplete && !doc->layout_failed && doc->nblocks==1 &&
        doc->text && !strncmp(entry->text,"# " BENCH_HEADING "\n",sizeof("# " BENCH_HEADING "\n")-1))
      body=doc->text+doc->blocks[0].start;
    if (entry->doc_state!=RF_DOC_READY || !*entry->id || doc->frame!=app->frame || !body || !doc->rows || !doc->count) {
      v.missing=1;
      continue;
    }
    char id[64], marker[24];
#ifdef RF_BENCH_LARGE
    int agent=i%BENCH_PARTICIPANTS;
    if (agent==1) snprintf(id,sizeof id,BENCH_CHILD "/bench-message-%03d",i+1);
    else if (agent) snprintf(id,sizeof id,"worker-%03d/bench-message-%03d",agent,i+1);
    else
#endif
      snprintf(id,sizeof id,"bench-message-%03d",i+1);
    snprintf(marker,sizeof marker,"Station %03d:",i+1);
    v.wrong |= i==BENCH_MESSAGES-1 ? strcmp(entry->id,BENCH_MESSAGE)!=0 || strcmp(body,BENCH_HEADING)!=0 :
      strcmp(entry->id,id)!=0 || strncmp(body,marker,strlen(marker))!=0;
  }
  return v;
}

static BenchViewport deep_reader(const App *app)
{
  const RFReader *r=&app->pane->reader;
  const RFMarkdown *d=&r->doc;
  if (strcmp(r->source,BENCH_ROOT) || strcmp(r->selection,BENCH_MESSAGE))
    return (BenchViewport){.missing=1,.wrong=1};
  int visible=SDL_max(0,SDL_min(reader_height(app),app->height-app->pane->presentation.offset)-READER_TOP);
  int end=(r->scroll+visible+RF_MD_LINE-1)/RF_MD_LINE;
  BenchViewport v={.first=r->scroll/RF_MD_LINE,.end=end,.window=d->rows};
  if (!visible || r->state!=RF_DOC_READY || d->frame!=app->frame || !d->has_pieces || d->incomplete ||
      d->layout_failed || (d->flow ? end>d->rows : d->laid!=d->nblocks || end>d->rows+1)) {
    v.missing=1;
    return v;
  }
  int text=0, i=rf_md_first(d,v.first);
  for (int row=v.first;row<end && row<d->rows;++row) {
    int block=document_block(d,row), ink=0, grid=0;
    for (;i<d->count && d->runs[i].row==row;++i) {
      const RFMarkdownRun *run=&d->runs[i];
      if (block<0 || run->block!=block) { v.wrong=1; continue; }
      const RFBlock *b=&d->blocks[block];
      int x=run->x-b->pan;
      grid |= run->grid;
      if (!run->n || x>=app->width-40 || x+run->w<=0) continue;
      ink=1;
      if (b->cols && run->n>=6 && !memcmp(run->text,"Ridge ",6)) v.marks|=DEEP_TABLE;
      if (b->code && run->n>=8 && !memcmp(run->text,"station=",8)) v.marks|=DEEP_CODE;
    }
    if (block<0) continue; /* Inter-block spacing. */
    const RFBlock *b=&d->blocks[block];
    if (!ink) {
      /* The fixture's fenced code has a trailing newline; a table can
       * publish a divider as its own row. Neither is missing text. */
      if (!(b->cols && grid) && !(b->code && !b->partial && row==b->bottom-1)) v.missing=1;
      continue;
    }
    text=1;
    if ((!block && b->heading) || (!d->flow && block==d->nblocks-1)) {
      const char *label=rf_md_copy(d,block);
      if (label && !block && !strcmp(label,BENCH_HEADING)) v.marks|=DEEP_HEAD;
      if (label && block==d->nblocks-1 && !strcmp(label,BENCH_TAIL)) v.marks|=DEEP_TAIL;
    }
  }
  v.missing |= !text;
  return v;
}

/* aim encodes direction and a one-based leading-row threshold. Each leg
 * has to end on its own target, not merely generate motion somewhere. */
typedef struct {
  BenchViewport (*view)(const App *);
  int aim, min_refills, required_marks;
} BenchDeepLeg;

enum {
#ifdef RF_BENCH_LARGE
  DEEP_QUEUE_OUT, DEEP_QUEUE_BACK,
#endif
  DEEP_POD_OUT, DEEP_POD_BACK, DEEP_VIDEO_OUT, DEEP_VIDEO_BACK,
  DEEP_CHAT_OLDER, DEEP_CHAT_NEWER, DEEP_CHAT_REVERSE,
  DEEP_GOALS_OUT, DEEP_GOALS_BACK,
  DEEP_MD_OUT, DEEP_MD_MID, DEEP_MD_FAR, DEEP_MD_END,
  DEEP_MD_RETURN_FAR, DEEP_MD_RETURN_MID, DEEP_MD_RETURN_NEAR, DEEP_MD_TOP
};
#define DEEP_MD (DEEP_TABLE|DEEP_CODE)
static const BenchDeepLeg deep_legs[]={
#ifdef RF_BENCH_LARGE
  [DEEP_QUEUE_OUT]={deep_queue,151,2,0}, [DEEP_QUEUE_BACK]={deep_queue,-1,2,0},
  [DEEP_POD_OUT]={deep_all,151,2,0}, [DEEP_POD_BACK]={deep_all,-1,2,0},
#else
  [DEEP_POD_OUT]={deep_episodes,151,2,0}, [DEEP_POD_BACK]={deep_episodes,-1,2,0},
#endif
  [DEEP_VIDEO_OUT]={deep_playlist,81,3,0}, [DEEP_VIDEO_BACK]={deep_playlist,-1,3,0},
  [DEEP_CHAT_OLDER]={deep_chat,87-BENCH_MESSAGES,3,0}, [DEEP_CHAT_NEWER]={deep_chat,BENCH_MESSAGES-33,3,0},
  [DEEP_CHAT_REVERSE]={deep_chat,83-BENCH_MESSAGES,3,0},
  [DEEP_GOALS_OUT]={deep_goals,111,0,0}, [DEEP_GOALS_BACK]={deep_goals,-1,0,0},
  [DEEP_MD_OUT]={deep_reader,131,0,DEEP_MD}, [DEEP_MD_MID]={deep_reader,276,0,DEEP_MD},
  [DEEP_MD_FAR]={deep_reader,421,0,DEEP_MD}, [DEEP_MD_END]={deep_reader,1,0,DEEP_MD|DEEP_TAIL},
  [DEEP_MD_RETURN_FAR]={deep_reader,-421,0,DEEP_MD}, [DEEP_MD_RETURN_MID]={deep_reader,-276,0,DEEP_MD},
  [DEEP_MD_RETURN_NEAR]={deep_reader,-131,0,DEEP_MD}, [DEEP_MD_TOP]={deep_reader,-1,0,DEEP_MD|DEEP_HEAD}
};

static int deep_direction(const BenchDeepLeg *leg) { return leg->aim>0 ? 1 : -1; }

static int deep_target(const BenchDeepLeg *leg, BenchViewport v)
{
  int endpoints=leg->required_marks&DEEP_ENDPOINTS;
  return deep_direction(leg)*(v.first-(abs(leg->aim)-1))>=0 && (v.marks&endpoints)==endpoints;
}
