#ifndef RF_LIST_PREFETCH_H
#define RF_LIST_PREFETCH_H
#ifdef RF_NOC_CLIENT
#ifdef RF_HELM_MEDIA
#include "rec_podcast_load.h"
#endif
// @relation(RF-SW-HELM-020, scope=range_start, role=Implementation)
/* A replaceable workspace page and, if requested, a podcast Play snapshot.
 * Neither is a queue. Only the worker touches the second connection.
 * Neither SQLite nor a wait for I/O runs under the mailbox mutex. */
enum { REC_PAGE_STALE=-2 };
struct RFListLoader {
  SDL_Thread *thread;
  Uint32 wake;
  SDL_mutex *lock;
  SDL_cond *work;
  RFStore store;
  enum { PAGE_IDLE, PAGE_REQUESTED, PAGE_READY } state;
  int stop,first,n,articles,limit;
  int rebuild,count,unread_count;
  const char *status;
  unsigned generation;
  char scope[RF_ID_SIZE];
  RFRecSeek seek;
  RFRecSnapshot snapshot;
#ifdef RF_HELM_MEDIA
  RFPodLoader podcast;
#endif
  union { RFThread rooms[WIN_ROWS]; RFRecRow items[WIN_ROWS]; } rows;
};

static int load_rec_page(RFListLoader *l)
{
  RFStore *db=&l->store;
  RFRecSnapshot current;
  int n=-1;
  if (sqlite3_exec(db->db,"BEGIN",NULL,NULL,NULL)!=SQLITE_OK) return n;
  int podcast=l->articles==2;
  if (rec_snapshot_read(db,&current)) {
    if (l->rebuild) {
      /* Rank and count may both have changed. The old seek anchor is not
       * valid; fill one offset window from this same committed version. */
      l->count=rec_list_summary(db,l->scope,podcast,&l->unread_count);
      if (l->count>=0 && sqlite3_errcode(db->db)==SQLITE_OK) {
        l->first=SDL_min(l->first,SDL_max(0,l->count-WIN_ROWS));
        l->limit=SDL_min(WIN_ROWS,l->count-l->first);
        l->status=*l->scope ? "" : rec_collection_status(db,podcast);
        n=rec_collection_fetch(db,l->rows.items,l->limit,l->scope,l->first,(RFRecSeek){0},podcast);
        l->snapshot=current;
      }
    } else {
      n=rec_same_page(&l->snapshot,&current,podcast,l->scope) ?
        rec_collection_fetch(db,l->rows.items,l->limit,l->scope,l->first,l->seek,podcast) : REC_PAGE_STALE;
    }
  }
  if (rf_store_commit(db)!=SQLITE_OK) {
    rf_store_rollback(db);
    return -1;
  }
  return n;
}

static int list_motion(const Pane *p)
{
  return p->down || p->lv.fling || p->lv.bar;
}

static int lists_moving(const App *a)
{
  for (int i=LIST;i<=a->leaf;++i)
    if (a->panes[i].screen==LIST && list_motion(&a->panes[i])) return 1;
  return 0;
}

static int rec_page_motion(const App *a)
{
  return list_motion(a->pane) || lists_moving(a);
}

static int load_pages(void *context)
{
  RFListLoader *l=context;
  SDL_LockMutex(l->lock);
  for (;;) {
    while (!l->stop && l->state!=PAGE_REQUESTED
#ifdef RF_HELM_MEDIA
        && l->podcast.state!=POD_LOAD_REQUESTED
#endif
      ) SDL_CondWait(l->work,l->lock);
    if (l->stop) break;
#ifdef RF_HELM_MEDIA
    if (l->podcast.state==POD_LOAD_REQUESTED) pod_load_read(&l->podcast,&l->store,l->lock);
    else
#endif
    {
      SDL_UnlockMutex(l->lock);
      if (l->articles) l->n=load_rec_page(l);
      else {
        size_t n=0;
        int rc=rf_store_threads_at_service(&l->store,RF_MESS,l->scope,l->first,l->rows.rooms,WIN_ROWS,&n);
        l->n=rc==SQLITE_OK ? (int)n : -1;
      }
      SDL_LockMutex(l->lock);
      l->state=PAGE_READY;
    }
    SDL_UnlockMutex(l->lock);
    SDL_Event event={.type=l->wake};
    SDL_PushEvent(&event);
    SDL_LockMutex(l->lock);
  }
  SDL_UnlockMutex(l->lock);
  return 0;
}
static void loader_close(RFListLoader *l)
{
  if (!l) return;
  if (l->thread) {
    SDL_LockMutex(l->lock);
    l->stop=1;
#ifdef RF_HELM_MEDIA
    pod_load_reset(&l->podcast);
#endif
    SDL_CondSignal(l->work);
    SDL_UnlockMutex(l->lock);
    SDL_WaitThread(l->thread,NULL);
  }
  if (l->work) SDL_DestroyCond(l->work);
  if (l->lock) SDL_DestroyMutex(l->lock);
  rf_store_close(&l->store);
  free(l);
}
static RFListLoader *loader_open(const char *path)
{
  RFListLoader *l=calloc(1,sizeof *l);
  if (!l) return NULL;
  l->wake=SDL_RegisterEvents(1);
  if (l->wake!=(Uint32)-1 && sqlite3_open_v2(path,&l->store.db,SQLITE_OPEN_READONLY|SQLITE_OPEN_NOMUTEX,NULL)==SQLITE_OK &&
      sqlite3_busy_timeout(l->store.db,500)==SQLITE_OK && (l->lock=SDL_CreateMutex()) &&
      (l->work=SDL_CreateCond()) && (l->thread=SDL_CreateThread(load_pages,"list-pages",l))) return l;
  loader_close(l);
  return NULL;
}
/* Called under the mailbox lock after a successful replacement read.
 * The old page cannot supply an identity at an uncovered destination.
 * Keep the requested offset, bounded by the new extent if it shrank. */
static int take_rec_rebuild(App *a,const RFListLoader *l)
{
  Pane *p=a->pane;
  int height=list_height(a);
  double pos=p->lv.pos;
  if (l->count<p->count) pos=fmin(pos,fmax(0.,(double)l->count*RF_CELL_HEIGHT-height));
  RFRange span=rf_visible((int)pos,height,RF_CELL_HEIGHT,l->count);
  if (span.first<span.end && (span.first<(size_t)l->first || span.end>(size_t)(l->first+l->n))) return 0;
  p->lv.drag_anchor+=pos-p->lv.pos;
  p->lv.pos=pos;
  p->count=l->count;
  p->generation=++a->next_generation;
  if (l->rebuild) p->rec.unread_count=l->unread_count;
  p->rec.snapshot=l->snapshot;
  p->rec.pending=rec_snapshot_pending(&l->snapshot,l->articles==2);
  p->rec.first=l->first;
  p->rec.n=l->n;
  p->rec.page_stale=0;
  strcpy(p->rec.status,l->status);
  memcpy(p->rec.rows,l->rows.items,l->n*sizeof(RFRecRow));
  return 1;
}

/* First fill is part of opening/rebuilding a model. Once populated,
 * retain it until a replacement covers the viewport, even on reversal.
 * -1 asks resting REC to rebuild an invalidated snapshot. */
static int prefetch_page(App *a,RFRange visible,int articles)
{
  Pane *p=a->pane;
  RFListLoader *l=a->loader;
  int *first=articles ? &p->rec.first : &p->win_first;
  int *n=articles ? &p->rec.n : &p->win_n;
  if (!l || !*n || visible.first>=visible.end) return 0;
  int top=(int)visible.first,end=(int)visible.end;
  int missing=top<*first || end>*first+*n;
  int moving=articles && rec_page_motion(a);
  int last=p->count>WIN_ROWS ? (int)p->count-WIN_ROWS : 0;
  int want=top-WIN_OVER;
  if (want<0) want=0;
  if (want>last) want=last;
  SDL_LockMutex(l->lock);
  if (l->state==PAGE_READY) {
    int current=l->generation==p->generation && l->articles==articles;
    if (current && articles) current=!strcmp(l->scope,p->thread);
    if (!current && a->multi) {
      /* A visible ancestor must not discard its descendant's READY
       * while the strip is preparing both panes (or vice versa). */
      for (int i=LIST;i<=a->leaf;++i) {
        Pane *owner=&a->panes[i];
        int x=pane_x(a,i);
        if (owner!=p && owner->generation==l->generation && x<a->viewport_w && x+a->width>0) {
          SDL_UnlockMutex(l->lock);
          return 1;
        }
      }
    }
    if (current && articles && l->rebuild) {
      l->state=PAGE_IDLE;
      if (!moving || l->n!=l->limit || (missing && take_rec_rebuild(a,l))) {
        if (moving && l->n!=l->limit) p->notice="Could not load list page";
        SDL_UnlockMutex(l->lock);
        return moving ? 1 : -1;
      }
      current=0; /* Wrong destination now; keep the old page and coalesce. */
    }
    if (current && articles) {
      int read=1, stale=l->n==REC_PAGE_STALE ||
        !rec_same_page(&p->rec.snapshot,&l->snapshot,articles==2,p->thread);
      /* In motion, the page extends the model we are already displaying.
       * It need not be the latest commit, only the same scoped projection.
       * At rest it must also match a fresh read, not a pinned UI transaction. */
      if (!moving) {
        SDL_UnlockMutex(l->lock);
        RFRecSnapshot latest;
        read=sqlite3_get_autocommit(a->store.db) && rec_snapshot_read(&a->store,&latest);
        SDL_LockMutex(l->lock);
        stale=stale || !read || !rec_same_page(&l->snapshot,&latest,articles==2,p->thread);
        if (read) {
          p->rec.motion_check=0;
          p->rec.pending=rec_snapshot_pending(&latest,articles==2);
        }
      }
      if (!read || stale) {
        l->state=PAGE_IDLE;
        if (!moving) {
          if (!read) p->notice="Could not load list page";
          SDL_UnlockMutex(l->lock);
          return read ? -1 : 1;
        }
        p->rec.page_stale=1;
        current=0;
      }
    }
    if (current && l->n<SDL_min(WIN_ROWS,p->count-l->first) && want==l->first) {
      /* Don't spin on a failed read or a shorter, newly committed model.
       * A later input or revision can request another page. */
      l->state=PAGE_IDLE;
      if (l->n<0) p->notice="Could not load list page";
      SDL_UnlockMutex(l->lock);
      return 1;
    }
    if (current && l->first<=top && l->first+l->n>=end &&
        (abs(l->first-want)<abs(*first-want) || missing)) {
      *first=l->first; *n=l->n;
      if (articles) memcpy(p->rec.rows,l->rows.items,*n*sizeof(RFRecRow));
      else memcpy(p->win_threads,l->rows.rooms,*n*sizeof(RFThread));
      missing=0;
    }
    l->state=PAGE_IDLE;
  }
  int rebuild=articles && p->rec.page_stale;
  int near_edge=want!=*first && ((top-*first<14 && *first>0) || (*first+*n-end<14 && *first+*n<p->count));
  /* Only replace a moving model after a version conflict AND a window miss.
   * Compatible prefetches (including those made obsolete by input) never recount. */
  if (l->state==PAGE_IDLE && (rebuild ? moving && missing && end-top<=WIN_ROWS : near_edge)) {
    l->first=want; l->articles=articles; l->generation=p->generation;
    l->rebuild=rebuild;
    l->limit=SDL_min(WIN_ROWS,p->count-want);
    snprintf(l->scope,sizeof l->scope,"%s",articles ? p->thread : p->service);
    l->seek=(RFRecSeek){0};
    if (articles) l->snapshot=p->rec.snapshot;
    int anchor=want-*first+(want<*first ? WIN_ROWS-1 : 0);
    if (articles && !rebuild && *l->scope && anchor>=0 && anchor<*n) {
      const RFRecRow *row=&p->rec.rows[anchor];
      l->seek.direction=want<*first ? -1 : 1;
      l->seek.stamp=row->order;
      l->seek.tie=row->tie;
      snprintf(l->seek.id,sizeof l->seek.id,"%s",row->id);
    }
    l->state=PAGE_REQUESTED;
    SDL_CondSignal(l->work);
  }
  SDL_UnlockMutex(l->lock);
  return 1;
}
// @relation(RF-SW-HELM-020, scope=range_end)
#endif
#endif
