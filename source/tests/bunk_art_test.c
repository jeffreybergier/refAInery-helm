/* Offline framebuffer test and synthetic selector capture. */
#define SDL_MAIN_HANDLED
#include "../shared/ui.h"

static SDL_Rect bunk_frame, zoom_frame;
static int zoom_room;

static void capture_room(RFFactory *factory, SDL_Renderer *r, const RFTheme *theme,
                         int room, SDL_Rect frame, Uint32 phase)
{
  if (room == RF_ROOM_BUNK) bunk_frame = frame;
  rf_factory_draw(factory,r,theme,room,frame,phase);
}

static void capture_zoom(RFFactory *factory, SDL_Renderer *r, const RFTheme *theme,
                         int room, SDL_Rect frame, Uint32 phase)
{
  zoom_room = room;
  zoom_frame = frame;
  rf_factory_snapshot(factory,r,theme,room,frame,phase);
}

#define main helm_main
#define rf_factory_draw capture_room
#define rf_factory_snapshot capture_zoom
#include "../shared/main.c"
#undef rf_factory_snapshot
#undef rf_factory_draw
#undef main

#define CHECK(expr) do { if (!(expr)) { \
  fprintf(stderr, "BUNK art:%d: %s (%s)\n", __LINE__, #expr, SDL_GetError()); \
  exit(1); \
} } while (0)

// @relation(RF-SWT-BUNK-ART, scope=range_start, role=Test)
/* Use the actual room renderer, including its atlas and copy to the target. */
static void check_bunk(SDL_Renderer *r, RFFactory *factory, const RFTheme *theme)
{
  enum { W = 156, H = W * 23 / 36 };
  const SDL_Rect frame = {0, 0, W, H};
  const SDL_Color marker = {255, 0, 255, 255};
  Uint32 rec[H][W], bunk[H][W];
  rf_fill(r, frame, marker);
  rf_factory_draw(factory, r, theme, RF_ROOM_REC, frame, 0);
  CHECK(!SDL_RenderReadPixels(r, &frame, SDL_PIXELFORMAT_ARGB8888, rec, sizeof rec[0]));
  rf_fill(r, frame, marker);
  rf_factory_draw(factory, r, theme, RF_ROOM_BUNK, frame, 0);
  CHECK(!SDL_RenderReadPixels(r, &frame, SDL_PIXELFORMAT_ARGB8888, bunk, sizeof bunk[0]));
  int changed = 0;
  for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
    CHECK(bunk[y][x] != 0xffff00ff); /* Missing slot or incomplete texture copy. */
    changed += bunk[y][x] != rec[y][x];
  }
  CHECK(changed > W*H/20); /* Not a fallback copy of the REC room. */
}

/* Every intermediate navigation phase is driven by synthetic wall time. The
 * camera may change the destination, but not the already displayed atlas. */
static void check_room_zoom(App *app, RFModule module)
{
  RFFactory *f = &app->factory;
  app->factory_phase = 0;
  draw(app);
  CHECK(f->surface && f->surface->w == 720 && f->surface->h == 4*460);
  size_t bytes = (size_t)f->surface->pitch * f->surface->h;
  unsigned char *home_pixels = malloc(bytes);
  CHECK(home_pixels);
  memcpy(home_pixels,f->surface->pixels,bytes);

  for (int back=0; back<2; ++back) {
    app->leaf = LIST;
    app->pane = &app->panes[LIST];
    app->pane->screen = LIST;
    app->pane->module = module;
    if (back) CHECK(go(app,HOME));
    Uint32 start = 840;
    app->enter_started = app->factory_start = start;
    app->entering = app->room_transition = app->factory_moving = 1;
    app->dir = back ? -1 : 1;
    app->slide = RF_ROOM_PHASES;
    int last_width = 0;
    for (unsigned phase=0; phase<=RF_ROOM_PHASES; ++phase) {
      Uint32 now = start + (phase*1000 + RF_MOTION_HZ - 1)/RF_MOTION_HZ;
      advance_effects(app,now);
      CHECK(app->enter_t == phase && app->slide == RF_ROOM_PHASES-(int)phase);
      zoom_room = -1;
      draw(app);
      int room_visible = back ? phase > RF_ROOM_PHASES/2 && phase < RF_ROOM_PHASES
                              : phase < RF_ROOM_PHASES/2;
      if (phase<RF_ROOM_PHASES || !back)
        CHECK(zoom_room == (room_visible ? module_room(module) : -1));
      if (room_visible) {
        CHECK(zoom_frame.w > 0);
        if (last_width) CHECK(back ? zoom_frame.w < last_width : zoom_frame.w > last_width);
        last_width = zoom_frame.w;
      }
      CHECK(!memcmp(home_pixels,f->surface->pixels,bytes));
    }
  }
  /* The first Home frame after the zoom reuses the artwork. Subsequent
   * ambient frames pick up wall time, not an animation backlog. */
  advance_effects(app,app->enter_started+(RF_ROOM_PHASES*1000+RF_MOTION_HZ-1)/RF_MOTION_HZ+RF_FACTORY_STEP_MS);
  draw(app);
  CHECK(memcmp(home_pixels,f->surface->pixels,bytes));
  CHECK(f->phase[RF_ROOM_MESS] == app->factory_phase && f->phase[RF_ROOM_FLOOR] == app->factory_phase &&
        f->phase[RF_ROOM_REC] == app->factory_phase);
  free(home_pixels);
}

/* The two contrasting quilts must survive the actual selector's downsampling.
 * Count neighborhoods, not exact samples or a snapshot hash. */
static void check_berths(SDL_Renderer *r, SDL_Rect frame, int light)
{
  CHECK(frame.w > 0 && frame.h > 0);
  SDL_Color *pixels = malloc((size_t)frame.w * frame.h * sizeof *pixels);
  CHECK(pixels);
  CHECK(!SDL_RenderReadPixels(r,&frame,SDL_PIXELFORMAT_RGBA32,pixels,frame.w * (int)sizeof *pixels));
  const SDL_Color upper = light ? (SDL_Color){53,127,124,255} : (SDL_Color){59,147,136,255};
  const SDL_Color lower = light ? (SDL_Color){79,121,172,255} : (SDL_Color){87,93,155,255};
  int seen_upper = 0, seen_lower = 0;
  for (int y=0; y<frame.h; ++y) for (int x=0; x<frame.w; ++x) {
    if (x*100 < 44*frame.w || x*100 > 56*frame.w) continue;
    int top = y*100 >= 20*frame.h && y*100 < 44*frame.h;
    int bottom = y*100 >= 44*frame.h && y*100 < 70*frame.h;
    if (!top && !bottom) continue;
    SDL_Color p = pixels[y*frame.w+x], cloth = top ? upper : lower;
    if (abs(p.r-cloth.r) < 34 && abs(p.g-cloth.g) < 34 && abs(p.b-cloth.b) < 34) {
      if (top) ++seen_upper;
      else ++seen_lower;
    }
  }
  CHECK(seen_upper >= frame.w * frame.h / 300);
  CHECK(seen_lower >= frame.w * frame.h / 300);
  free(pixels);
}

static void check_sync_art(App *app)
{
  RFFactory *f=&app->factory;
  const RFTheme *theme=app->theme;
  Uint32 now=1680;
  app->animate_feedback=1;
  app->factory_start=now;
  app->factory_moving=1;
  advance_effects(app,now);
  draw(app);
  Uint32 phase[RF_ROOM_COUNT];
  memcpy(phase,f->phase,sizeof phase);

  activate_control(app,ELEM_SYNC);
  advance_effects(app,now+=RF_FACTORY_STEP_MS);
  int offset=app->overlay.offset;
  CHECK(app->overlay.moving && offset>0);
  advance_effects(app,now+=RF_FACTORY_STEP_MS);
  CHECK(app->overlay.moving && app->overlay.offset<offset);
  draw(app);
  CHECK(!memcmp(phase,f->phase,sizeof phase));

  advance_effects(app,now+=RF_PRESENT_MS);
  CHECK(app->sync_open && !app->overlay.moving && !app->overlay.offset);
  for (int i=0;i<6;++i) draw(app); /* Finish the normal text budget. */
  CHECK(!app->dirty && !animating(app));
  advance_effects(app,now+=RF_FACTORY_STEP_MS);
  CHECK(!app->dirty);

  /* Purging the atlas can recreate the held phase without retained pixels. */
  SDL_Event memory={.type=SDL_APP_LOWMEMORY};
  CHECK(input(app,app->window,&memory));
  CHECK(!f->texture);
  draw(app);
  CHECK(f->theme==theme && f->ready==(1u<<RF_ROOM_COUNT)-1);
  CHECK(f->phase[RF_ROOM_REC]==phase[RF_ROOM_REC]);

  /* A theme change cannot reuse the wrong art. */
  const RFTheme *other=theme==&rf_after_hours ? &rf_cleanroom : &rf_after_hours;
  apply_theme(app,other);
  draw(app);
  CHECK(f->theme==other && f->ready==(1u<<RF_ROOM_COUNT)-1);
  memcpy(phase,f->phase,sizeof phase);

  dismiss_presentation(app,ELEM_SYNC_CLOSE,now);
  advance_effects(app,now+=RF_DISMISS_MS/2);
  CHECK(app->sync_open && app->overlay.moving && app->overlay.offset>0);
  draw(app);
  CHECK(!memcmp(phase,f->phase,sizeof phase));
  advance_effects(app,now+=RF_DISMISS_MS/2);
  CHECK(!app->sync_open && !app->overlay.moving);
  draw(app);
  CHECK(!memcmp(phase,f->phase,sizeof phase));
  advance_effects(app,now+=RF_FACTORY_STEP_MS);
  draw(app);
  CHECK(f->phase[RF_ROOM_REC]==rf_motion_factory_phase(now));

  memcpy(phase,f->phase,sizeof phase);
  activate_control(app,ELEM_SYNC);
  advance_effects(app,now);
  advance_effects(app,now+RF_PRESENT_MS);
  advance_effects(app,app->factory_start+RF_FACTORY_ACTIVE_MS);
  CHECK(!app->factory_moving);
  dismiss_presentation(app,ELEM_SYNC_CLOSE,app->factory_start+RF_FACTORY_ACTIVE_MS);
  advance_effects(app,app->factory_start+RF_FACTORY_ACTIVE_MS+RF_DISMISS_MS);
  CHECK(!app->sync_open && !animating(app));
  draw(app); /* Reveal. */
  draw(app); /* An unrelated repaint after the ambient window expired. */
  CHECK(!memcmp(phase,f->phase,sizeof phase));
}

static void compare(int w, int h, const RFTheme *theme, const char *capture)
{
  SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0,w,h,32,SDL_PIXELFORMAT_ARGB8888);
  CHECK(surface);
  App *app = calloc(1,sizeof *app);
  CHECK(app && rf_store_open(&app->store,":memory:")==SQLITE_OK);
  app->renderer = SDL_CreateSoftwareRenderer(surface);
  CHECK(app->renderer);
  app->theme = theme;
  app->pane = &app->panes[HOME];
  app->networked = 1; /* Show the real four-room selector without any transport. */
  check_bunk(app->renderer, &app->factory, theme);
  layout_surface(app,w,h,0);
  bunk_frame = (SDL_Rect){0};
  /* Pay the regular per-frame text bake budget before taking the capture. */
  for (int i=0; i<6; ++i) draw(app);
  CHECK(!app->ui.next_frame);
  SDL_Rect bounds = {0,0,w,h};
  SDL_Rect visible;
  CHECK(SDL_IntersectRect(&bounds,&bunk_frame,&visible) && SDL_RectEquals(&visible,&bunk_frame));
  check_berths(app->renderer,bunk_frame,theme == &rf_cleanroom);
  if (capture) {
    CHECK(!SDL_SaveBMP(surface,capture));
    printf("%s: %dx%d selector, %dx%d BUNK artwork\n",capture,w,h,bunk_frame.w,bunk_frame.h);
  }
  check_room_zoom(app,RF_REC);
  check_room_zoom(app,RF_FLOOR);
  check_sync_art(app);
  rf_ui_purge(&app->ui);
  rf_factory_clear(&app->factory);
  rf_store_close(&app->store);
  SDL_DestroyRenderer(app->renderer);
  SDL_FreeSurface(surface);
  free(app);
}

static void read_room(SDL_Renderer *r, SDL_Rect frame, Uint32 *pixels)
{
  CHECK(!SDL_RenderReadPixels(r,&frame,SDL_PIXELFORMAT_ARGB8888,pixels,frame.w*4));
  CHECK(pixels[0]!=0xffff00ff);
  rf_fill(r,frame,(SDL_Color){255,0,255,255});
}

static void check_atlas_updates(void)
{
  enum { W=720, H=460 };
  const SDL_Rect frame = {0,0,W,H};
  SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0,W,H,32,SDL_PIXELFORMAT_ARGB8888);
  CHECK(surface);
  SDL_Renderer *r = SDL_CreateSoftwareRenderer(surface);
  CHECK(r);
  Uint32 *before = malloc(W*H*sizeof *before), *after = malloc(W*H*sizeof *after);
  CHECK(before && after);
  RFFactory atlas={0}, fresh={0};
  const RFTheme *themes[]={&rf_after_hours,&rf_cleanroom,&rf_after_hours};
  const Uint32 phases[]={0,1,23,74,191,257,444,713,1543,12345,88881,UINT32_MAX,0};
  for (size_t t=0;t<SDL_arraysize(themes);++t) {
    const RFTheme *theme=themes[t];
    /* A cold zoom, including after a theme switch, paints only its room. */
    rf_factory_snapshot(&atlas,r,theme,RF_ROOM_REC,frame,phases[0]);
    CHECK(atlas.ready == (1u << RF_ROOM_REC));
    read_room(r,frame,before);
    rf_factory_snapshot(&atlas,r,theme,RF_ROOM_REC,frame,phases[1]);
    read_room(r,frame,after);
    CHECK(!memcmp(before,after,W*H*sizeof *before));
    CHECK(atlas.phase[RF_ROOM_REC] == phases[0]);

    /* A linearly magnified slot can sample the neighboring row. A cold
     * neighbor must supply the current theme's backdrop, not old texels. */
    Uint32 soot = SDL_MapRGBA(surface->format,theme->soot.r,theme->soot.g,theme->soot.b,theme->soot.a);
    for (int room=1;room<RF_ROOM_COUNT;++room) {
      SDL_Rect src={0,room*H-1,W,2}, dst={0,0,W,2};
      CHECK(!SDL_RenderCopy(r,atlas.texture,&src,&dst));
      CHECK(!SDL_RenderReadPixels(r,&dst,SDL_PIXELFORMAT_ARGB8888,after,W*4));
      for (int i=0;i<2*W;++i) CHECK(after[i]==soot);
    }

    for (int room=0;room<RF_ROOM_COUNT;++room) {
      /* SDL's software renderer can leave the last draw's clip on the
       * backing surface even after the renderer clip has been disabled. */
      SDL_Rect previous={0,RF_ROOM_REC*H,W,H};
      CHECK(SDL_SetClipRect(atlas.surface,&previous));
      rf_factory_draw(&atlas,r,theme,room,frame,phases[0]);
      read_room(r,frame,before);
      rf_factory_draw(&fresh,r,theme,room,frame,phases[0]);
      read_room(r,frame,after);
      CHECK(!memcmp(before,after,W*H*sizeof *before));
      rf_factory_clear(&fresh);
      for (size_t i=1;i<SDL_arraysize(phases);++i) {
        rf_factory_draw(&atlas,r,theme,room,frame,phases[i]);
        read_room(r,frame,after);
        if (i==2) {
          int stationary = theme==&rf_cleanroom && room==RF_ROOM_BUNK;
          CHECK((memcmp(before,after,W*H*sizeof *before)==0)==stationary);
        }
        /* No seams, stale pixels, or painter-order changes from partial
         * updates: warmed texture pixels must match a full cold paint. */
        rf_factory_draw(&fresh,r,theme,room,frame,phases[i]);
        read_room(r,frame,before);
        CHECK(!memcmp(before,after,W*H*sizeof *before));
        rf_factory_clear(&fresh);
      }
    }
  }
  rf_factory_clear(&atlas);
  CHECK(!atlas.ready && !atlas.theme && !atlas.texture && !atlas.surface && !atlas.shell && !atlas.brush);
  rf_factory_snapshot(&atlas,r,&rf_after_hours,RF_ROOM_FLOOR,frame,74);
  CHECK(atlas.ready == (1u << RF_ROOM_FLOOR) && atlas.phase[RF_ROOM_FLOOR] == 74);
  rf_factory_clear(&atlas);
  /* Zoom must freeze the room phase, not magnify a low-res snapshot.
   * A backing-scale change must also rebuild the animated atlas. */
  for (int scale=2;scale<=4;scale++) {
    CHECK(!SDL_RenderSetScale(r,scale,scale));
    SDL_Rect card={0,0,360,230};
    rf_factory_draw(&atlas,r,&rf_after_hours,RF_ROOM_FLOOR,card,23);
    CHECK(atlas.surface && atlas.surface->w==360*scale && atlas.surface->h==230*scale*RF_ROOM_COUNT);
    rf_factory_snapshot(&atlas,r,&rf_after_hours,RF_ROOM_FLOOR,frame,74);
    CHECK(atlas.phase[RF_ROOM_FLOOR]==23);
    if (scale<4) {
      int width,height;
      CHECK(atlas.zoom && !SDL_QueryTexture(atlas.zoom,NULL,NULL,&width,&height));
      CHECK(width==1440 && height==920 && atlas.zoom_phase==23);
      SDL_Texture *snapshot=atlas.zoom;
      rf_factory_snapshot(&atlas,r,&rf_after_hours,RF_ROOM_FLOOR,frame,99);
      CHECK(atlas.zoom==snapshot && atlas.zoom_phase==23);
    } else CHECK(!atlas.zoom);
    rf_factory_draw(&atlas,r,&rf_after_hours,RF_ROOM_FLOOR,card,74);
    CHECK(!atlas.zoom);
    rf_factory_draw(&fresh,r,&rf_after_hours,RF_ROOM_FLOOR,card,74);
    size_t bytes=(size_t)atlas.surface->pitch*230*scale;
    CHECK(!memcmp((Uint8 *)atlas.surface->pixels+RF_ROOM_FLOOR*bytes,
                  (Uint8 *)fresh.surface->pixels+RF_ROOM_FLOOR*bytes,bytes));
    rf_factory_clear(&fresh);
  }
  rf_factory_clear(&atlas);
  free(after);
  free(before);
  SDL_DestroyRenderer(r);
  SDL_FreeSurface(surface);
}

int main(int argc, char **argv)
{
  if (argc != 1 && argc != 5) {
    fprintf(stderr,"usage: %s [AFTER-NORMAL.bmp AFTER-MIN.bmp CLEAN-NORMAL.bmp CLEAN-MIN.bmp]\n",argv[0]);
    return 2;
  }
  SDL_SetMainReady();
  CHECK(!SDL_Init(SDL_INIT_VIDEO));
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY,"linear");
  check_atlas_updates();
  compare(WIDTH,HEIGHT,&rf_after_hours,argc == 5 ? argv[1] : NULL);
  compare(320,320,&rf_after_hours,argc == 5 ? argv[2] : NULL);
  compare(WIDTH,HEIGHT,&rf_cleanroom,argc == 5 ? argv[3] : NULL);
  compare(320,320,&rf_cleanroom,argc == 5 ? argv[4] : NULL);
  SDL_Quit();
  puts("BUNK art: fourth room rendered in both themes");
  return 0;
}
// @relation(RF-SWT-BUNK-ART, scope=range_end)
