/* Included by rec_view_test.c; do not start a real NOC connection. */
static unsigned worker_starts;
int capture_worker_start(RFNocWorker *worker)
{
  assert(!worker);
  ++worker_starts;
  return 0;
}

static int deny_upgrade_index(void *unused,int action,const char *name,const char *table,
                              const char *database,const char *trigger)
{
  (void)unused; (void)table; (void)database; (void)trigger;
  return action==SQLITE_CREATE_INDEX && !strcmp(name,"rec_list_history") ? SQLITE_DENY : SQLITE_OK;
}

static void check_upgrade_presentation(void)
{
  char path[]=".startup-view-test-XXXXXX";
  int fd=mkstemp(path);
  assert(fd>=0 && !close(fd));
  App *a=calloc(1,sizeof *a);
  assert(a && rf_store_open(&a->store,path)==SQLITE_OK);
  a->pane=a->panes;
  a->networked=1;
  a->theme=&rf_after_hours;
  a->window=SDL_CreateWindow("startup",0,0,360,600,SDL_WINDOW_HIDDEN);
  assert(a->window);
  a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
  assert(a->renderer);
  layout(a,a->window);
  assert(sqlite3_set_authorizer(a->store.db,deny_upgrade_index,NULL)==SQLITE_OK);
  assert(!rf_rec_list_indexed(&a->store));
  cache_boot_begin(a);
  assert(advance(a,0)==1 && !a->loader && !worker_starts);
  assert(render_frame(a,NULL)==0 && a->ui.ink_bytes>0 && !worker_starts);
  a->cache_due=SDL_GetTicks();
  assert(advance(a,0)==1 && a->cache_rc==SQLITE_AUTH);
  assert(!a->loader && !worker_starts && a->networked && sqlite3_get_autocommit(a->store.db));
  assert(!rf_rec_list_indexed(&a->store));
  assert(render_frame(a,NULL)==0 && advance(a,0)==0); /* failure stays visible; no automatic retries */
  assert(native_frame_wait(a,0,SDL_GetTicks(),0)<0);
  SDL_Rect card=card_box(a,0);
  SDL_Event tap={.button={.type=SDL_MOUSEBUTTONDOWN,.button=SDL_BUTTON_LEFT,.x=card.x+1,.y=card.y+1}};
  assert(input(a,a->window,&tap));
  tap.type=SDL_MOUSEBUTTONUP;
  assert(input(a,a->window,&tap) && a->leaf==HOME && !a->dirty);
  assert(sqlite3_set_authorizer(a->store.db,NULL,NULL)==SQLITE_OK);
  SDL_Rect retry=cache_retry_box(a);
  tap.button.x=retry.x+retry.w/2;
  tap.button.y=retry.y+retry.h/2;
  assert(input(a,a->window,&tap) && advance(a,0)==0); /* stale release is not a retry */
  tap.type=SDL_MOUSEBUTTONDOWN;
  assert(input(a,a->window,&tap));
  tap.type=SDL_MOUSEBUTTONUP;
  assert(input(a,a->window,&tap) && advance(a,0)==1 && !worker_starts);
  assert(render_frame(a,NULL)==0);
  a->cache_due=SDL_GetTicks();
  assert(advance(a,0)==1 && a->cache_rc==SQLITE_OK && worker_starts==1 && a->loader);
  assert(a->networked && a->leaf==HOME && !a->cache_boot && rf_rec_list_indexed(&a->store));
  loader_close(a->loader);
  rf_store_close(&a->store);
  release_textures(a);
  SDL_DestroyRenderer(a->renderer);
  SDL_DestroyWindow(a->window);
  free(a);
  assert(!unlink(path));
}
