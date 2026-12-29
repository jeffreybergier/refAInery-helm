/* Offline framebuffer test and synthetic selector capture. */
#define SDL_MAIN_HANDLED
#include "../shared/ui.h"

static SDL_Rect bunk_frame;

static void capture_room(RFFactory *factory, SDL_Renderer *r, const RFTheme *theme,
                         int room, SDL_Rect frame, Uint32 phase)
{
  if (room == RF_ROOM_BUNK) bunk_frame = frame;
  rf_factory_draw(factory,r,theme,room,frame,phase);
}

#define main helm_main
#define rf_factory_draw capture_room
#include "../shared/main.c"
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

static void compare(int w, int h, const RFTheme *theme, const char *capture)
{
  SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0,w,h,32,SDL_PIXELFORMAT_ARGB8888);
  CHECK(surface);
  App *app = calloc(1,sizeof *app);
  CHECK(app);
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
  rf_ui_purge(&app->ui);
  rf_factory_clear(&app->factory);
  SDL_DestroyRenderer(app->renderer);
  SDL_FreeSurface(surface);
  free(app);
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
  compare(WIDTH,HEIGHT,&rf_after_hours,argc == 5 ? argv[1] : NULL);
  compare(320,320,&rf_after_hours,argc == 5 ? argv[2] : NULL);
  compare(WIDTH,HEIGHT,&rf_cleanroom,argc == 5 ? argv[3] : NULL);
  compare(320,320,&rf_cleanroom,argc == 5 ? argv[4] : NULL);
  SDL_Quit();
  puts("BUNK art: fourth room rendered in both themes");
  return 0;
}
// @relation(RF-SWT-BUNK-ART, scope=range_end)
