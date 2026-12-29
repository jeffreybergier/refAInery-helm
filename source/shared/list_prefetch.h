#ifndef RF_LIST_PREFETCH_H
#define RF_LIST_PREFETCH_H
#ifdef RF_NOC_CLIENT
// @relation(RF-SW-HELM-020, scope=range_start, role=Implementation)
/* One connected workspace list (Chats or a REC collection) at a time. One
 * mailbox, never a queue. Only the worker touches the second connection.
 * Neither SQLite nor a wait for I/O runs under the mailbox mutex. */
struct RFListLoader {
  SDL_Thread *thread;
  Uint32 wake;
  SDL_mutex *lock;
  SDL_cond *work;
  RFStore store;
  enum { PAGE_IDLE, PAGE_REQUESTED, PAGE_READY } state;
  int stop,first,n,articles;
  unsigned generation;
  char scope[RF_ID_SIZE];
  RFRecSeek seek;
  union { RFThread rooms[WIN_ROWS]; RFRecRow items[WIN_ROWS]; } rows;
};
static int load_pages(void *context)
{
  RFListLoader *l=context;
  SDL_LockMutex(l->lock);
  for (;;) {
    while (!l->stop && l->state!=PAGE_REQUESTED) SDL_CondWait(l->work,l->lock);
    if (l->stop) break;
    SDL_UnlockMutex(l->lock);
    if (l->articles) l->n=rec_collection_fetch(&l->store,l->rows.items,WIN_ROWS,l->scope,l->first,l->seek,l->articles==2);
    else {
      size_t n=0;
      int rc=rf_store_threads_at_service(&l->store,RF_MESS,l->scope,l->first,l->rows.rooms,WIN_ROWS,&n);
      l->n=rc==SQLITE_OK ? (int)n : -1;
    }
    SDL_LockMutex(l->lock);
    l->state=PAGE_READY;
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
/* First fill is part of opening/rebuilding a model. Once populated,
 * retain it until a replacement covers the viewport, even on reversal. */
static int prefetch_page(App *a,RFRange visible,int articles)
{
  Pane *p=a->pane;
  RFListLoader *l=a->loader;
  int *first=articles ? &p->rec.first : &p->win_first;
  int *n=articles ? &p->rec.n : &p->win_n;
  if (!l || !*n || visible.first>=visible.end) return 0;
  int top=(int)visible.first,end=(int)visible.end;
  int last=p->count>WIN_ROWS ? (int)p->count-WIN_ROWS : 0;
  int want=top-WIN_OVER;
  if (want<0) want=0;
  if (want>last) want=last;
  SDL_LockMutex(l->lock);
  if (l->state==PAGE_READY) {
    int current=l->generation==p->generation && l->articles==articles;
    if (current && l->n<SDL_min(WIN_ROWS,p->count-l->first) && want==l->first) {
      /* Don't spin on a failed read or a shorter, newly committed model.
       * A later input or revision can request another page. */
      l->state=PAGE_IDLE;
      if (l->n<0) p->notice="Could not load list page";
      SDL_UnlockMutex(l->lock);
      return 1;
    }
    if (current && l->first<=top && l->first+l->n>=end &&
        (abs(l->first-want)<abs(*first-want) || top<*first || end>*first+*n)) {
      *first=l->first; *n=l->n;
      if (articles) memcpy(p->rec.rows,l->rows.items,*n*sizeof(RFRecRow));
      else memcpy(p->win_threads,l->rows.rooms,*n*sizeof(RFThread));
    }
    l->state=PAGE_IDLE;
  }
  if (l->state==PAGE_IDLE && want!=*first &&
      ((top-*first<14 && *first>0) || (*first+*n-end<14 && *first+*n<p->count))) {
    l->first=want; l->articles=articles; l->generation=p->generation;
    snprintf(l->scope,sizeof l->scope,"%s",articles ? p->thread : p->service);
    l->seek=(RFRecSeek){0};
    int anchor=want-*first+(want<*first ? WIN_ROWS-1 : 0);
    if (articles && *l->scope && anchor>=0 && anchor<*n) {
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
