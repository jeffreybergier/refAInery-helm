// @relation(RF-SW-HELM-030, scope=line, role=Implementation)
/* One native chooser per application. No platform retains a Pane or an
 * App pointer: navigation invalidates the token before reusing a pane. */
static App *photo_owner;
static unsigned photo_serial;
static char photo_room[RF_ID_SIZE];
static void photo_draft_refresh(App *app)
{
  Pane *p=app->pane;
  RFPhoto d;
  (void)rf_photo_lookup(&app->store,p->thread,&d);
  if (p->picking && (!d.allowed || strcmp(p->photo_draft.account,d.account) ||
      strcmp(p->photo_draft.provider,d.provider))) {
    p->picking=0; photo_owner=NULL; p->notice="Photo permission changed";
  }
  if (p->photo_draft.key!=d.key) p->review_image=p->confirm_image=0;
  p->photo_draft=d;
  if (app->draft_texture_key==d.key) return;
  if (app->draft_texture) SDL_DestroyTexture(app->draft_texture);
  app->draft_texture=NULL; app->draft_texture_key=0;
  if (!d.key || d.w<1 || d.h<1 || d.w>RF_PREVIEW_EDGE || d.h>RF_PREVIEW_EDGE) return;
  /* Incremental BLOB access keeps the original out of the UI connection. */
  sqlite3_blob *blob=NULL;
  int size=d.w*d.h*4;
  void *pixels=malloc(size);
  if (pixels && sqlite3_blob_open(app->store.db,"main","photo_previews","preview",d.key,0,&blob)==SQLITE_OK &&
      sqlite3_blob_bytes(blob)==size && sqlite3_blob_read(blob,pixels,size,0)==SQLITE_OK) {
    SDL_Texture *t=SDL_CreateTexture(app->renderer,SDL_PIXELFORMAT_ABGR8888,SDL_TEXTUREACCESS_STATIC,d.w,d.h);
    if (t && !SDL_UpdateTexture(t,NULL,pixels,d.w*4)) {
      SDL_SetTextureBlendMode(t,SDL_BLENDMODE_BLEND);
      app->draft_texture=t; app->draft_texture_key=d.key;
    } else if (t) SDL_DestroyTexture(t);
  }
  sqlite3_blob_close(blob); free(pixels);
}

static int photo_available(const App *app)
{ return app->draft_texture && app->draft_texture_key==app->pane->photo_draft.key; }

static void photo_paint(App *app,SDL_Rect box)
{
  RFPhoto *d=&app->pane->photo_draft;
  if (!photo_available(app)) {
    rf_icon(&app->ui,RF_ICON_IMAGE,box.x+box.w/2,box.y+box.h/2,app->theme->dim);
    return;
  }
  double scale=fmin((double)box.w/d->w,(double)box.h/d->h);
  int w=SDL_max(1,(int)round(d->w*scale)),h=SDL_max(1,(int)round(d->h*scale));
  SDL_Rect dst={box.x+(box.w-w)/2,box.y+(box.h-h)/2,w,h};
  SDL_RenderCopy(app->renderer,app->draft_texture,NULL,&dst);
}

static void photo_label(const RFPhoto *d,char label[64])
{
  const char *type=d->format==RF_HEIC ? "HEIC" : d->format==RF_PNG ? "PNG" : "JPEG";
  snprintf(label,64,"%s · %d KB",type,(d->size+1023)/1024);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
void rf_photo_complete(unsigned token,int result,const unsigned char *bytes,int n,const void *rgba,int w,int h)
{
  App *app=photo_owner;
  if (!app || !token) return;
  Pane *p=&app->panes[app->leaf];
  if (p->picking!=token || p->module!=RF_MESS || p->screen!=DETAIL || strcmp(p->thread,photo_room)) return;
  app->dirty=1;
  if (result==RF_PICK_BUSY) { p->notice="Preparing photo…"; return; }
  p->picking=0; photo_owner=NULL;
  p->notice=NULL;
  if (result==RF_PICK_CANCEL) return;
  if (result==RF_PICK_DENIED) { p->notice="Allow photo access in Settings"; return; }
  if (result==RF_PICK_LARGE || n>RF_PHOTO_LIMIT) { p->notice="Choose a photo up to 8 MiB"; return; }
  int format=result==RF_PICK_READY && n>0 ? rf_photo_format(bytes,n) : 0;
  if (!format || (!rgba && format!=RF_HEIC)) { p->notice="Choose a still JPEG, PNG or HEIC"; return; }
  if (p->artwork[0] || p->view_root[0]) return;
  int rc=rf_photo_save(&app->store,p->thread,&p->photo_draft,bytes,n,format,rgba,w,h);
  if (rc) p->notice=rc==SQLITE_FULL ? "Photo storage full · remove a draft" :
    rc==SQLITE_AUTH ? "Photo permission changed" : "Photo not saved · check storage";
  else {
    Pane *active=app->pane; app->pane=p;
    photo_draft_refresh(app);
    if (!photo_available(app)) p->notice="Preview unavailable";
    app->pane=active;
  }
}

static void photo_begin(App *app,int document)
{
  Pane *p=app->pane;
  if (!p->photo_draft.allowed || p->photo_draft.key || p->picking || p->composing || p->artwork[0] ||
      p->module!=RF_MESS || p->view_root[0] || !draft_flush(app)) return;
  stop_text(app); app->resume_editor=NULL;
  p->notice=NULL; app->dirty=1;
#ifdef __IPHONEOS__
  if (document<0 && rf_ios_photo_sources()>1) { p->image_sources=1; return; }
#else
  (void)document;
#endif
  photo_owner=app;
  snprintf(photo_room,sizeof photo_room,"%s",p->thread);
  if (!++photo_serial) ++photo_serial;
  p->picking=photo_serial;
#ifdef __EMSCRIPTEN__
  extern void rf_web_choose_photo(unsigned);
  rf_web_choose_photo(p->picking);
#elif defined(__IPHONEOS__)
  if (!rf_ios_photo_open(app->window,p->picking,document>0)) rf_photo_complete(p->picking,RF_PICK_DENIED,NULL,0,NULL,0,0);
#elif !defined(RF_TEST_PLATFORM_EDITOR)
  rf_photo_complete(p->picking,RF_PICK_CANCEL,NULL,0,NULL,0,0);
  p->notice="Photo picker unavailable";
#endif
}
