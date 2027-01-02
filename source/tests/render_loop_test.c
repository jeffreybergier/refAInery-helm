/* Exercise the app's update and render steps with SDL's dummy software renderer. */
#define SDL_MAIN_HANDLED
#define RF_TEST_PLATFORM_EDITOR
#include <SDL.h>
#include <unistd.h>

static unsigned presents, draws_at_last_present;
static void count_present(SDL_Renderer *renderer);
static int opened,deny_copy;
static int record_url(const char *url)
{
  if (strcmp(url,"https://example.invalid/guide")) abort();
  ++opened;
  return 0;
}
static int write_clipboard(const char *s)
{
  return deny_copy ? -1 : SDL_SetClipboardText(s);
}
static Uint32 replay_clock;
static Uint32 app_ticks(void) { return replay_clock ? replay_clock : SDL_GetTicks(); }
#define SDL_GetTicks app_ticks
#define SDL_OpenURL record_url
#define SDL_SetClipboardText write_clipboard
#define SDL_RenderPresent count_present
#define main helm_main
#include "../shared/main.c"
#undef main
#undef SDL_RenderPresent
#undef SDL_OpenURL
#undef SDL_SetClipboardText
#undef SDL_GetTicks

static App *active_app;
static void count_present(SDL_Renderer *renderer)
{
  SDL_RenderPresent(renderer);
  ++presents;
  if (active_app) draws_at_last_present = active_app->frame;
}

#define CHECK(expr) do { if (!(expr)) { \
  fprintf(stderr, "render loop:%d: %s\n", __LINE__, #expr); exit(1); \
} } while (0)

/* A push moves the complete pane. Sample the real renderer, not just the
 * curve: the same header and rows must be at the same local pixels. */
static void check_panel_push(int columns)
{
  int w=columns*WIDTH+(columns-1), target=w-WIDTH;
  SDL_Surface *surface=SDL_CreateRGBSurfaceWithFormat(0,w,HEIGHT,32,SDL_PIXELFORMAT_ARGB8888);
  App *a=calloc(1,sizeof *a);
  CHECK(a && surface && rf_store_open(&a->store,":memory:")==SQLITE_OK);
  a->renderer=SDL_CreateSoftwareRenderer(surface);
  CHECK(a->renderer);
  a->theme=&rf_after_hours;
  a->pane=a->panes;
  a->animate_feedback=1;
  layout_surface(a,w,HEIGHT,0);
  activate_control(a,ELEM_MESS);
  CHECK(a->leaf==LIST && pane_x(a,LIST)>=w);
  if (columns>1) {
    advance_effects(a,a->enter_started+380);
    CHECK(!a->entering && !a->slide);
    activate_control(a,ELEM_ROWS);
    CHECK(a->leaf==WORKSPACE_DEPTH && pane_x(a,a->leaf)==w+1);
  }
  Uint32 start=a->enter_started=UINT32_MAX-50;
  advance_effects(a,start+115);
  int leading=target+(columns>1 ? 235 : 234);
  CHECK(pane_x(a,a->leaf)==leading);
  CHECK(pane_at(a,leading)==a->pane && !pane_at(a,leading-1));
  if (columns==3) CHECK(pane_x(a,LIST)==WIDTH+1);
  if (columns==2) CHECK(pane_x(a,LIST)>0 && pane_x(a,LIST)<234);
  Uint32 moving[170][120],rest[170][120];
  SDL_Rect crop={234,0,120,170};
  if (columns==1) {
    for (int i=0;i<4;i++) draw(a);
    CHECK(!SDL_RenderReadPixels(a->renderer,&crop,SDL_PIXELFORMAT_ARGB8888,moving,sizeof moving[0]));
  }
  /* Even when the display skips across 230 ms, present the collision. */
  advance_effects(a,start+234);
  CHECK(pane_x(a,a->leaf)==target && !a->ghost.view.lv);
  advance_effects(a,start+305);
  CHECK(pane_x(a,a->leaf)==target+14);
  if (columns>1) CHECK(pane_x(a,LIST)+WIDTH+1==target);
  advance_effects(a,start+380);
  CHECK(!a->entering && !a->slide && pane_x(a,a->leaf)==target);
  if (columns==1) {
    draw(a);
    crop.x=0;
    CHECK(!SDL_RenderReadPixels(a->renderer,&crop,SDL_PIXELFORMAT_ARGB8888,rest,sizeof rest[0]));
    CHECK(!memcmp(moving,rest,sizeof rest));
  }
  if (columns==1) {
    activate_control(a,ELEM_ROWS);
    CHECK(a->leaf==WORKSPACE_DEPTH && pane_x(a,a->leaf)==WIDTH);
    advance_effects(a,a->enter_started+230);
    CHECK(!pane_x(a,a->leaf));
    advance_effects(a,a->enter_started+305);
    CHECK(pane_x(a,a->leaf)==14);
  }
  CHECK(go(a,CHAT_DEPTH));
  layout_surface(a,390,600,0);
  advance_effects(a,a->enter_started+305);
  CHECK(!a->entering && pane_x(a,a->leaf)==0);
  a->animate_feedback=0;
  CHECK(go(a,CHAT_DEPTH+1));
  CHECK(!a->entering && !a->slide && !a->ghost.view.lv && pane_x(a,a->leaf)==0);
  rf_factory_clear(&a->factory);
  rf_ui_purge(&a->ui);
  rf_store_close(&a->store);
  SDL_DestroyRenderer(a->renderer);
  SDL_FreeSurface(surface);
  free(a);
}

static void check_native_cadence(void)
{
  App *app = calloc(1, sizeof *app);
  CHECK(app);
  const Uint32 origin = UINT32_MAX - 57; /* Cross the SDL clock wrap mid-motion. */
  CHECK(native_frame_wait(app, origin, origin, 0) == -1);
  app->dirty = 1;
  app->background = 1;
  CHECK(native_frame_wait(app, origin, origin, 0) == -1);
  app->background = 0;
  CHECK(native_frame_wait(app, origin, origin, 1) == 0); /* Present supplied VSync. */
  app->motion_sampled = origin;
  CHECK(native_frame_wait(app, origin, origin + 14, 0) == 3);
  Uint32 sampled = origin;
  for (unsigned phase = 0; phase < 60; ++phase) {
    app->motion_sampled = sampled;
    Uint32 now = sampled + 14;
    int wait = native_frame_wait(app, origin, now, 0);
    CHECK(wait == (phase % 3 == 2 ? 2 : 3));
    sampled = now + wait;
  }
  CHECK(sampled - origin == 1000);

  app->dirty = 0;
  app->entering = 1;
  app->enter_started = origin;
  app->slide = RF_SLIDE_PHASES;
  /* Input may sample early, and navigation has its own epoch. */
  app->motion_sampled = origin + 14;
  CHECK(native_frame_wait(app, origin - 20, origin + 14, 0) == 3);
  /* Navigation may also start during the update, after the clock sample. */
  app->motion_sampled = origin - 1;
  CHECK(native_frame_wait(app, origin - 20, origin + 14, 0) == 3);
  app->motion_sampled = origin;
  CHECK(native_frame_wait(app, origin - 20, origin + 108, 0) == 0);
  advance_effects(app, origin + 108);
  CHECK(app->slide == RF_SLIDE_PHASES - 6); /* Skip expired phases after a stall. */
  app->motion_sampled = origin + 108;
  int wait = native_frame_wait(app, origin - 20, origin + 108, 0);
  CHECK(wait == 9);
  advance_effects(app, origin + 108 + wait);
  CHECK(app->slide == RF_SLIDE_PHASES - 7);
  free(app);
}

/* A pending single activation must wake the native idle at the first tick
 * that can dispatch it — strictly past the double-tap window — instead of a
 * coarse 32 ms poll, and must never spin once the tap is held or overdue. */
static void check_tap_deadline(void)
{
  App *app = calloc(1, sizeof *app);
  CHECK(app);
  app->leaf = LIST;
  const Uint32 origin = UINT32_MAX - 57; /* Cross the clock wrap, as above. */
  CHECK(document_wait_ms(app, origin) == -1); /* No pending tap: idle stays unbounded. */
  app->panes[LIST].tap = (RFDocTap){.serial = 7, .when = origin};
  /* Inside the window, sleep until the dispatch tick, not up to 32 ms. */
  CHECK(document_wait_ms(app, origin + 100) == DOCUMENT_DOUBLE_MS + 1 - 100);
  /* The window edge is still a double-tap: wait the final tick, never early. */
  CHECK(document_wait_ms(app, origin + DOCUMENT_DOUBLE_MS) == 1);
  /* Held past the deadline — finger down or a preview awaiting repaint —
   * the coarse poll returns; a spin would starve the UI thread. */
  CHECK(document_wait_ms(app, origin + DOCUMENT_DOUBLE_MS + 1) == 32);
  CHECK(document_wait_ms(app, origin + 2 * DOCUMENT_DOUBLE_MS) == 32);
  /* The nearest deadline among open panes wins, not the first. */
  app->panes[HOME].tap = (RFDocTap){.serial = 8, .when = origin};
  app->panes[LIST].tap = (RFDocTap){.serial = 9, .when = origin - 50};
  CHECK(document_wait_ms(app, origin + 200) == DOCUMENT_DOUBLE_MS + 1 - 250);
  app->panes[HOME].tap = (RFDocTap){0};
  /* A deadline crossing the SDL clock wrap keeps the same semantics. */
  const Uint32 wrap = UINT32_MAX - 100;
  app->panes[LIST].tap = (RFDocTap){.serial = 10, .when = wrap};
  CHECK(document_wait_ms(app, wrap + 200) == DOCUMENT_DOUBLE_MS + 1 - 200);
  CHECK(document_wait_ms(app, wrap + DOCUMENT_DOUBLE_MS) == 1);
  CHECK(document_wait_ms(app, wrap + DOCUMENT_DOUBLE_MS + 1) == 32);
  free(app);
}

/* Sample the actual framebuffer, not the viewport SDL reports back. */
static void check_sliding_layer(App *app)
{
  SDL_Renderer *r = app->renderer;
  SDL_Rect full;
  SDL_RenderGetViewport(r, &full);
  int old_height = app->height;
  app->height = full.h - 32; /* Leave room below the pane, as for a keyboard. */
  RFPresentation layer = {.offset = app->height / 2};
  SDL_Rect pane = {24, 0, full.w - 24, app->height};
  CHECK(!SDL_SetRenderDrawColor(r, 0, 0, 0, 255) && !SDL_RenderClear(r));
  CHECK(!SDL_RenderSetViewport(r, &pane));
  layer_begin(app, &layer, 0);
  SDL_Rect header = {0, 0, pane.w, 40}, clip = {4, 8, 12, 12};
  rf_fill(r, header, (SDL_Color){255, 0, 0, 255});
  CHECK(!SDL_RenderSetClipRect(r, &clip));
  rf_fill(r, header, (SDL_Color){0, 255, 0, 255});
  CHECK(!SDL_RenderSetClipRect(r, NULL));
  CHECK(!SDL_RenderSetViewport(r, &full));
  app->height = old_height;

  SDL_Rect scan = {pane.x + 5, layer.offset - 1, 1, 22};
  Uint32 pixels[22];
  CHECK(!SDL_RenderReadPixels(r, &scan, SDL_PIXELFORMAT_ARGB8888, pixels, sizeof *pixels));
  CHECK((pixels[0] & 0xffffff) == 0);
  CHECK((pixels[1] & 0xffffff) == 0xff0000);
  CHECK((pixels[9] & 0xffffff) == 0x00ff00);
  CHECK((pixels[21] & 0xffffff) == 0xff0000);
}

static void check_done(App *app)
{
  app->pane->reader.text=sqlite3_mprintf("preview");
  RFControls query={.find_id=ELEM_CLOSE_TEXT};
  CHECK(modal_controls(app,&query) && query.result==ELEM_CLOSE_TEXT);
  SDL_Rect box=query.frame;
  CHECK(box.w==72 && box.h==44 && box.y==0);
  SDL_Color pixels[2][44][72];
  for (int hover=0;hover<2;++hover) {
    rf_ui_begin(&app->ui,app->renderer,app->theme,22+hover,8);
    RFControls pass={.paint=&app->ui,.hover=hover ? ELEM_CLOSE_TEXT : 0};
    CHECK(modal_controls(app,&pass));
    CHECK(!SDL_RenderReadPixels(app->renderer,&box,SDL_PIXELFORMAT_RGBA32,pixels[hover],sizeof pixels[0][0]));
  }
  CHECK(!memcmp(&pixels[0][NAV_BAR_H-1][36],&app->theme->edge,3));
  /* The inset hover surface has clipped corners and leaves the text centered. */
  CHECK(!memcmp(&pixels[0][5][4],&pixels[1][5][4],sizeof(SDL_Color)));
  CHECK(memcmp(&pixels[0][5][36],&pixels[1][5][36],sizeof(SDL_Color)));
  CHECK(memcmp(&pixels[0][22][4],&pixels[1][22][4],sizeof(SDL_Color)));
  int left=72,right=-1,top=44,bottom=-1;
  for (int y=0;y<NAV_BAR_H-1;++y) for (int x=0;x<72;++x) {
    if (pixels[0][y][x].r<100) continue;
    if (x<left) left=x;
    if (x>right) right=x;
    if (y<top) top=y;
    if (y>bottom) bottom=y;
  }
  CHECK(right>left && bottom>top && abs(left+right-71)<=2 && abs(top+bottom-43)<=2);
  reader_close(&app->pane->reader);
  rf_ui_purge(&app->ui);
}

// @relation(RF-SWT-HELM-009, scope=range_start, role=Test)
static void check_routes(void)
{
  RFRoute r;
  char url[RF_URL_SIZE];
  const char *cases[]={"/", "/mess", "/mess/line", "/mess/messages", "/mess/chats", "/mess/chats/~IWE6Yg", "/mess/chats/r/~JGU",
    "/mess/threads/r/root", "/mess/threads/r/root/reply", "/mess/mail", "/mess/mail/a",
    "/mess/mail/a/~SU4vQk9Y", "/mess/mail/a/~SU4vQk9Y/~6ZuqIyU", "/mess/mail/~fllR", "/mess/mail/~JTJG", "/floor",
    "/floor?scope=progress", "/floor?scope=managed", "/floor?scope=pi", "/floor?scope=all",
    "/floor/jobs/job?scope=managed&tier=3&order=newest&errors=1",
    "/floor/sessions/lead/stats?scope=managed&tier=3&order=newest&errors=1&tab=agents&sort=timeline",
    "/floor/sessions/lead/stats?tab=tools&sort=calls",
    "/floor/entries/s/2/body?sort=cost&fromStats=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
    "/floor/sessions/child?tier=2&order=oldest&errors=0",
    "/floor/jobs/request?scope=progress", "/floor/runs/run?scope=managed", "/floor/sessions/s?scope=pi",
    "/floor/entries/s/2/~NDU6MDAwMDAx?scope=all", "/floor/sessions/~YT9i?scope=pi",
    "/floor/jobs/request", "/floor/runs/run", "/floor/sessions/s", "/floor/entries/s/2/~NDU6MDAwMDAx"};
  for (size_t i=0;i<SDL_arraysize(cases);++i) {
    CHECK(rf_route_parse(cases[i],&r));
    CHECK(rf_route_format(&r,url) && !strcmp(url,cases[i]));
  }
  CHECK(rf_route_parse("/mess/mail/a/~SU4vQk9Y/~6ZuqIyU",&r));
  CHECK(!strcmp(r.id[1],"IN/BOX") && !strcmp(r.id[2],"雪#%"));
  CHECK(rf_route_parse("/mess/mail/~fllR",&r) && !strcmp(r.id[0],"~YQ"));
  memset(r.id[0],'?',RF_ID_SIZE-1);
  CHECK(rf_route_format(&r,url) && !strchr(url,'%') && rf_route_parse(url,&r));
  CHECK(strlen(r.id[0])==RF_ID_SIZE-1 && r.id[0][RF_ID_SIZE-2]=='?');
  const char *bad[]={"/mess/mail/~", "/mess/mail/~a", "/mess/mail/~YQ", "/mess/mail/~Lx", "/mess/mail/~Lw==",
    "/mess/mail/~AA", "/mess/mail/~wIA", "/mess/mail/%2F", "/mess/", "/mess/chats//e", "/mess/mail/a/b/c/d", "/floor/jobs/%00", "/floor/jobs/%",
    "/floor/jobs/%GG", "/mess/mail/%0A", "/mess/mail/%C0%80", "/floor/entries/s/5/x", "/floor/jobs/a?token=x",
    "/floor?", "/floor?scope=", "/floor?scope=x", "/floor?scope=pi&scope=pi", "/floor?scope=all&",
    "/floor/sessions/s/stats?tab=tools&sort=cost", "/floor/sessions/s/stats?tab=overview&sort=errors",
    "/floor/sessions/s/stats?tab=usage&tab=agents", "/floor/sessions/s?fromStats=002",
    "/floor/sessions/s?sort=cost", "/floor/jobs/x?tab=usage", "/floor/sessions/s/stats?tab=invalid",
    "/floor/jobs/request?tier=2&tier=3", "/floor?errors=0", "/floor/sessions/key?keep=1",
    "/floor?scope=pi&token=a", "/mess?scope=managed", "/floor/jobs/?scope=progress"};
  for (size_t i=0;i<SDL_arraysize(bad);++i) CHECK(!rf_route_parse(bad[i],&r));
  memset(url,'z',sizeof url); memcpy(url,"/floor/jobs/",12); url[sizeof url-1]=0;
  CHECK(!rf_route_parse(url,&r));
}
// @relation(RF-SWT-HELM-009, scope=range_end)

// @relation(RF-SWT-HELM-POD-001, scope=range_start, role=Test)
static void check_podcast_routes(void)
{
  RFRoute r;
  char url[RF_URL_SIZE];
  const char *paths[]={"/rec/podcasts","/rec/podcasts/settings","/rec/podcasts/feeds/up-next",
    "/rec/podcasts/items/0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"};
  for (size_t i=0;i<SDL_arraysize(paths);++i) {
    CHECK(rf_route_parse(paths[i],&r) && !rf_route_media(r.kind));
    CHECK(rf_route_format(&r,url) && !strcmp(url,paths[i]));
  }
  CHECK(!rf_route_parse("/rec/podcasts/items/up-next",&r));
  CHECK(!rf_route_parse("/rec/podcasts/feeds/unread",&r));
  CHECK(!rf_route_parse("/rec/podcasts/settings/other",&r));
}
// @relation(RF-SWT-HELM-POD-001, scope=range_end)

#include "../deps/md4c/md4c.h"
static unsigned markdown_parses;
int __real_md_parse(const MD_CHAR *,MD_SIZE,const MD_PARSER *,void *);
int __wrap_md_parse(const MD_CHAR *text,MD_SIZE len,const MD_PARSER *parser,void *context)
{
  ++markdown_parses;
  return __real_md_parse(text,len,parser,context);
}

#include "reader_benchmark.h"
#include "reader_layout_test.h"
#include "reader_modal_test.h"
#include "task_marker_test.h"
#include "floor_load_test.h"
#include "floor_anchor_test.h"
#include "mess_load_test.h"
#include "keyboard_motion_test.h"

int main(int argc, char **argv)
{
  if (argc==2 && !strcmp(argv[1],"--keyboard-motion")) {
    CHECK(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER));
    check_keyboard_motion(); SDL_Quit(); return 0;
  }
  if (argc==2 && !strcmp(argv[1],"--mess-only")) { check_mess_load(); return 0; }
  if (argc==1) check_mess_load();
  int profile=argc==2 && !strcmp(argv[1],"--floor-profile");
  if (argc==2 && !strcmp(argv[1],"--floor-churn-profile")) profile=2;
  int reader_only=argc>=2 && !strcmp(argv[1],"--reader-only");
  int reader_bench=argc==2 && !strcmp(argv[1],"--reader-benchmark");
  int modal_profile=argc==2 && !strcmp(argv[1],"--reader-modal-profile");
  int anchor_only=argc==2 && !strcmp(argv[1],"--floor-anchor-only");
  if (anchor_only) { check_floor_anchor_replay(); return 0; }
  int task_markers=argc==2 && !strcmp(argv[1],"--task-markers");
  if (!reader_only && !reader_bench && !modal_profile && !task_markers) {
    if (!profile) check_floor_anchor_replay();
    check_floor_load(profile);
  }
  if (profile || (argc==2 && !strcmp(argv[1],"--floor-only"))) return 0;
  check_native_cadence();
  check_tap_deadline();
  check_routes();
  check_podcast_routes();
  RFRoute rec_route;
  CHECK(rf_route_parse("/rec/items/story",&rec_route) && rec_route.kind==LINK_ARTICLE);
  RFMarkdown doc={0};
  // @relation(RF-SWT-REC-006, scope=line, role=Test)
  CHECK(rf_markdown(&doc,"## Hello\n日本 **bold** [link](https://example.org/)\n[unsafe](javascript:alert)\n> quote\n---\n```\nx*y*z\n```",280));
  CHECK(doc.rows>=6 && doc.runs[0].style==RF_ROW_TITLE);
  int links=0,strong=0;
  for (int i=0;i<doc.count;++i) {
    if (doc.runs[i].url) { CHECK(!strcmp(doc.runs[i].url,"https://example.org/")); ++links; }
    if (doc.runs[i].style==RF_HEADLINE) {
      /* Bold text must follow the Japanese prefix without overlapping it. */
      CHECK(i>0 && doc.runs[i].row==doc.runs[i-1].row && doc.runs[i].x>doc.runs[i-1].x);
      CHECK(doc.runs[i].n==4 && !memcmp(doc.runs[i].text,"bold",4));
      ++strong;
    }
  }
  CHECK(links==1 && strong==1);
  CHECK(rf_markdown(&doc,"[Read \\[more\\]](https://example.org/)",320));
  CHECK(doc.count==1 && doc.runs[0].url && doc.runs[0].n==11 && !memcmp(doc.runs[0].text,"Read [more]",11));
  CHECK(!rf_external_link("https://a\001b/") && !rf_external_link("http://user@evil.test/"));
  rf_markdown_clear(&doc);
  CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) == 0);
  if (argc==1) check_keyboard_motion();
  for (int columns=1;columns<=3;columns++) check_panel_push(columns);
  App *app = calloc(1, sizeof *app);
  CHECK(app);
  active_app = app;
  app->pane = &app->panes[HOME];
  app->window = SDL_CreateWindow("test", 0, 0, WIDTH, HEIGHT, SDL_WINDOW_HIDDEN);
  CHECK(app->window);
  app->renderer = SDL_CreateRenderer(app->window, -1, SDL_RENDERER_SOFTWARE);
  CHECK(app->renderer);
  app->theme = &rf_after_hours;
  if (!reader_bench && !modal_profile) {
    check_task_markers(app);
    check_task_marker_copy(app);
  }
  if (task_markers || reader_bench || modal_profile) {
    if (modal_profile) reader_modal_profile(app);
    else if (reader_bench) reader_benchmark(app);
    SDL_DestroyRenderer(app->renderer);
    SDL_DestroyWindow(app->window);
    free(app);
    SDL_Quit();
    return 0;
  }
  check_reader_layout(app);
  check_reader_jump_and_failure(app);
  const char *probe=reader_only && argc>2 ? argv[2] : NULL;
  if (!probe || !strcmp(probe,"tap")) check_reader_scrolled_tap(app);
  if (!probe || !strcmp(probe,"resize")) check_reader_resize_frontier();
  if (!probe || !strcmp(probe,"blocks")) {
    check_reader_large_blocks();
    check_reader_max_document_jump();
  }
  if (!probe || !strcmp(probe,"sync")) check_reader_sync_page(app,0);
  if (!probe || !strcmp(probe,"revoked")) check_reader_sync_page(app,1);
  if (!probe || !strcmp(probe,"pan")) check_reader_modal_pan_resize(app);
  if (!probe || !strcmp(probe,"pan-clamp")) check_reader_resize_pan_limit();
  if (!probe || !strcmp(probe,"modal")) {
    check_reader_modal_frames(app);
    check_reader_modal_scroll(app);
  }
  if (reader_only) {
    SDL_DestroyRenderer(app->renderer);
    SDL_DestroyWindow(app->window);
    free(app);
    SDL_Quit();
    return 0;
  }
  check_sliding_layer(app);
  /* Logical-point stair steps have no intermediate shades. Exercise the
   * actual control paint path with text disabled at each backing scale. */
  for (int scale=1;scale<=4;scale++) {
    CHECK(!SDL_RenderSetScale(app->renderer,scale,scale));
    rf_ui_begin(&app->ui,app->renderer,app->theme,0,0);
    for (int shape=0;shape<3;shape++) {
      const RFTheme *t=app->theme;
      rf_fill(app->renderer,(SDL_Rect){0,0,40,40},t->soot);
      if (shape==2) rf_round_fill(&app->ui,(SDL_Rect){4,4,32,32},t->plate,7,0);
      else rf_control(&(RFControls){.paint=&app->ui},(RFControl){.id=1,.title="",
        .frame={0,0,40,40},.style=shape ? RF_CHECKBOX : RF_SELECTOR,.selected=shape});
      SDL_Color pixels[160][160];
      SDL_Rect area={0,0,40*scale,40*scale};
      CHECK(!SDL_RenderReadPixels(app->renderer,&area,SDL_PIXELFORMAT_RGBA32,pixels,sizeof pixels[0]));
      int mixed=0;
      for (int y=0;y<area.h;y++) for (int x=0;x<area.w;x++) {
        Uint8 v=pixels[y][x].r;
        mixed+=v!=t->plate.r && v!=t->edge.r && v!=t->soot.r && v!=t->dark.r && v!=t->signal.r && v!=t->brass.r;
      }
      CHECK(mixed>0);
    }
    /* Back and forward must stay equally sharp. SDL's software CopyEx
     * can shrink to logical size before flipping and stretching back. */
    rf_fill(app->renderer,(SDL_Rect){0,0,32,16},app->theme->soot);
    rf_icon(&app->ui,RF_ICON_PREVIOUS,8,8,app->theme->ink);
    rf_icon(&app->ui,RF_ICON_NEXT,24,8,app->theme->ink);
    SDL_Rect pair={0,0,32*scale,16*scale};
    Uint32 pair_pixels[64][128];
    CHECK(!SDL_RenderReadPixels(app->renderer,&pair,SDL_PIXELFORMAT_ARGB8888,pair_pixels,sizeof pair_pixels[0]));
    for (int y=0;y<pair.h;y++) for (int x=0;x<pair.w/2;x++)
      CHECK(pair_pixels[y][x]==pair_pixels[y][pair.w-1-x]);
    rf_progress_circle(&app->ui,24,24,13,.5,0);
    int side;
    CHECK(!SDL_QueryTexture(app->ui.progress_circle,NULL,NULL,&side,NULL) && side>=26*scale);
    const SDL_Color slices[]={app->theme->ink,app->theme->signal,app->theme->ink,app->theme->signal,app->theme->edge};
    rf_token_ring(&app->ui,51,51,(double[]){.25,.5,.75,1},slices);
    CHECK(!SDL_QueryTexture(app->ui.donut,NULL,NULL,&side,NULL) && side==102*scale);
  }
  CHECK(!SDL_RenderSetScale(app->renderer,1,1));
  rf_ui_purge(&app->ui);
  /* A mixed label must not reuse a differently colored text texture. */
  rf_ui_begin(&app->ui, app->renderer, app->theme, 0, 3);
  rf_label(&app->ui, "Hi 😆", 0, 0, 120, 1, RF_BODY);
  rf_label(&app->ui, "Hi 😆", 0, 0, 120, 1, RF_BODY_MUTED);
  rf_label(&app->ui, "Hi 😆", 0, 0, 120, 1, RF_BODY);
  CHECK(app->ui.misses == 2);
  CHECK(rf_straight_argb(0x80804000u) == 0x80ff8000u);
  CHECK(rf_straight_argb(0xffffca17u) == 0xffffca17u);
  CHECK(rf_straight_argb(0) == 0);
  /* Retina changes the raster, not the logical size of the label. */
  CHECK(!SDL_RenderSetLogicalSize(app->renderer, WIDTH / 2, HEIGHT / 2));
  rf_ui_begin(&app->ui, app->renderer, app->theme, 1, 3);
  rf_label(&app->ui, "Hi 😆", 0, 0, 120, 1, RF_BODY);
  CHECK(app->ui.misses == 1);
  for (int i = 0; i < RF_ICON_COUNT; ++i) {
    int pixels;
    rf_icon(&app->ui, (RFIcon)i, 24, 24, app->theme->brass);
    CHECK(!SDL_QueryTexture(app->ui.icons[i], NULL, NULL, &pixels, NULL));
    CHECK(pixels == 2 * rf_icon_size((RFIcon)i));
  }
  /* The unread badge and its knockout need native 2x coverage, not a
   * nearest-neighbour copy of a logical point circle. */
  for (int i = RF_ICON_HALO; i <= RF_ICON_DOT; ++i) {
    SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 255);
    SDL_RenderClear(app->renderer);
    rf_icon(&app->ui, (RFIcon)i, 16, 16, (SDL_Color){255,255,255,255});
    SDL_Color badge[64][64];
    SDL_Rect bounds = {0,0,64,64};
    CHECK(!SDL_RenderReadPixels(app->renderer,&bounds,SDL_PIXELFORMAT_RGBA32,badge,sizeof badge[0]));
    int blended = 0, radius = rf_icon_size((RFIcon)i);
    double area = 0;
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
      int alpha = badge[y][x].r;
      blended += alpha > 0 && alpha < 255;
      area += alpha / 255.;
    }
    CHECK(blended >= 4 * radius);
    CHECK(fabs(area - 3.14159265 * radius * radius) < 3);
  }
  /* More 2x text than fits in the cache, with a small frame budget.
   * Clear each frame so omitted labels cannot survive from an earlier pass. */
  rf_ui_purge(&app->ui);
  CHECK(!app->ui.icons[RF_ICON_ROBOT]);
  for (unsigned frame = 2; frame < 20; ++frame) {
    SDL_SetRenderDrawColor(app->renderer, 0, 0, 0, 255);
    SDL_RenderClear(app->renderer);
    rf_ui_begin(&app->ui, app->renderer, app->theme, frame, 2);
    for (int i = 0; i < 16; ++i) {
      char label[256];
      snprintf(label, sizeof label, "%02d. %s", i,
               "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"
               "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW");
      rf_label(&app->ui, label, 0, i == 15 ? 200 : 0, 480, 4, RF_BODY);
    }
    CHECK(app->ui.ink_bytes <= RF_TEXT_BYTES);
    if (frame < 18) continue;
    CHECK(!app->ui.next_frame);
    /* Verify the final label was actually drawn, not just dropped. */
    SDL_Rect area = { 0, 400, 100, 40 };
    Uint32 pixels[40][100];
    CHECK(!SDL_RenderReadPixels(app->renderer, &area, SDL_PIXELFORMAT_ARGB8888,
                                pixels, sizeof pixels[0]));
    int lit = 0;
    for (int y = 0; y < 40; ++y)
      for (int x = 0; x < 100; ++x) lit += !!(pixels[y][x] & 0xffffff);
    CHECK(lit);
  }
  CHECK(!SDL_RenderSetLogicalSize(app->renderer, WIDTH, HEIGHT));
  rf_ui_purge(&app->ui);
  app->animate_feedback = 1; /* Normal foreground UI. */
  layout(app, app->window);
  check_done(app);

  CHECK(advance(app, 0) == 1);
  CHECK(app->frame == 0 && presents == 0); /* Updating must not draw. */
  CHECK(render_frame(app, NULL) == 0);
  CHECK(draws_at_last_present == 1 && presents == 1);
  CHECK(app->ui.ink_bytes && app->ui.ink_bytes <= RF_TEXT_BYTES);
  for (int i = 0; app->dirty && i < 8; ++i) {
    CHECK(advance(app, 0) == 1);
    CHECK(render_frame(app, NULL) == 0);
  }
  CHECK(draws_at_last_present == presents);
  unsigned idle_frames = presents;
  CHECK(!app->dirty && !animating(app) && advance(app, 0) == 0);
  CHECK(app->frame == idle_frames && presents == idle_frames);

  SDL_Event exposed = { .window = { .type = SDL_WINDOWEVENT,
                                    .event = SDL_WINDOWEVENT_EXPOSED } };
  CHECK(SDL_PushEvent(&exposed) == 1);
  CHECK(advance(app, 0) == 1);
  CHECK(render_frame(app, NULL) == 0);
  CHECK(draws_at_last_present == idle_frames + 1 && presents == idle_frames + 1);
  CHECK(!app->dirty && advance(app, 0) == 0);
  SDL_Event low = { .type = SDL_APP_LOWMEMORY };
  CHECK(SDL_PushEvent(&low) == 1);
  (void)advance(app, 0);
  CHECK(!app->ui.ink_bytes);
  CHECK(!app->factory.ready && !app->factory.texture && !app->factory.shell);

  app->media_tex[0] = SDL_CreateTexture(app->renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, 32, 32);
  app->picker_tex[0] = SDL_CreateTexture(app->renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, 32, 32);
  CHECK(app->media_tex[0] && app->picker_tex[0]);
  SDL_Event lifecycle = { .type = SDL_APP_WILLENTERBACKGROUND };
  CHECK(SDL_PushEvent(&lifecycle) == 1 && SDL_PushEvent(&exposed) == 1);
  CHECK(advance(app, 0) == 0 && app->dirty);
  CHECK(!app->media_tex[0] && !app->picker_tex[0]);
  /* A temporary system bar can leave the renderer letterboxed even when
   * the window returns to exactly its original dimensions. */
  SDL_Rect inset = { 11, 0, WIDTH - 22, HEIGHT - 40 };
  CHECK(!SDL_RenderSetViewport(app->renderer, &inset));
  lifecycle.type = SDL_APP_DIDENTERFOREGROUND;
  CHECK(SDL_PushEvent(&lifecycle) == 1);
  CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  CHECK(app->factory.ready == ((1u << RF_ROOM_MESS) | (1u << RF_ROOM_FLOOR)));
  CHECK(app->factory.texture && app->factory.shell);
  SDL_Rect restored;
  SDL_RenderGetViewport(app->renderer, &restored);
  CHECK(!restored.x && !restored.y && restored.w == WIDTH && restored.h == HEIGHT);
  /* Re-bake purged labels over bounded frames, then return to idle. */
  for (int i = 0; app->dirty && i < 8; ++i)
    CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  CHECK(app->ui.ink_bytes && app->ui.ink_bytes <= RF_TEXT_BYTES);
  CHECK(advance(app, 0) == 0 && app->frame == presents);

  /* Motion policy: sample between endpoints, where the curves differ. */
  CHECK(rf_motion_phase(166, rf_motion_slide_phases(0)) == 9);
  CHECK(rf_motion_phase(167, rf_motion_slide_phases(0)) == 10);
  CHECK(rf_motion_phase(333, rf_motion_slide_phases(1)) == 19);
  CHECK(rf_motion_phase(334, rf_motion_slide_phases(1)) == 20);
  CHECK(rf_motion_slide(.25) == .15625);
  CHECK(rf_motion_strip(.75) == .84375);
  CHECK(rf_motion_player_fade(50) == 40 && rf_motion_player_fade(150) == 215);
  CHECK(rf_motion_theme_alpha(1) == 36);
  CHECK(rf_motion_room_veil(.25) == 127 && rf_motion_room_veil(.5) == 255);
  CHECK(rf_motion_room_pulse(RF_PULSE_PHASES/2) > .109);
  CHECK(rf_motion_ring_alpha(5) == 55 && rf_motion_ring_growth(5) == 6);
  CHECK(rf_motion_factory_phase(41) == 0 && rf_motion_factory_phase(42) == 1);
  CHECK(rf_motion_factory_seconds(24) == 1.0);

  /* Effects and destructive confirmation expire even without rendering;
   * include a tick wraparound in the synthetic timeline. */
  Uint32 start = (Uint32)-80;
  app->pane->pop_id = ELEM_BACK;
  app->pane->pop_started = app->fade_started = app->enter_started = start;
  app->entering = 1;
  app->slide = RF_SLIDE_PHASES;
  app->fade = RF_THEME_PHASES;
  app->pane->tier_open=1;
  app->animate_feedback=1;
  advance_effects(app,start);
  CHECK(app->pane->presentation.offset==app->height);
  advance_effects(app, start + 100);
  CHECK(app->slide == 4 && app->pane->pop_age == 6 && app->fade == 1);
  advance_effects(app, start + 170);
  CHECK(app->pane->presentation.offset == (int)round(app->height * .125));
  CHECK(!app->slide && !app->entering);
  advance_effects(app, start + 550);
  CHECK(!animating(app) && !app->slide && !app->pane->presentation.offset);
  CHECK(dismiss_id(app->pane)==ELEM_LIST_DISMISS);
  dismiss_presentation(app,dismiss_id(app->pane),start+550);
  advance_effects(app,start+720);
  CHECK(app->pane->presentation.offset == (int)round(app->height * .125) && animating(app));
  advance_effects(app,start+900);
  CHECK(!app->pane->tier_open && !animating(app) && app->frame==presents);
  app->animate_feedback=0;

  SDL_SetWindowSize(app->window, 820, 440);
  layout(app, app->window);
  int logical_w = 0, logical_h = 0;
  SDL_RenderGetLogicalSize(app->renderer, &logical_w, &logical_h);
  CHECK(logical_w == 820 && logical_h == 440);
  SDL_Rect floor = card_box(app, 1);
  CHECK(floor.y + floor.h < footer_top(app));
  CHECK(hit(app,app->width-30,30) == ELEM_FINISH);
  char display[RF_TITLE_SIZE];
  RFThread line = {.title="Aki (team) (LINE)",.provider="line"};
  CHECK(!strcmp(conversation_name(&line,display),"Aki (team)"));
  CHECK(!strcmp(service_badge(&line,""),"LINE") && !service_badge(&line,"line"));
  strcpy(line.provider,"imessage");
  CHECK(!strcmp(conversation_name(&line,display),line.title));
  strcpy(line.title,"Mina (iMessage)");
  CHECK(!strcmp(conversation_name(&line,display),"Mina"));
  strcpy(line.provider,"sms");
  CHECK(!strcmp(conversation_name(&line,display),"Mina"));
  CHECK(!strcmp(service_badge(&line,""),"SMS") && !service_badge(&line,"messages"));
  CHECK(hit(app, floor.x + floor.w - 1, floor.y + 1) == ELEM_FLOOR);

  /* Geometry and input must agree even before the next draw. */
  app->pane = &app->panes[LIST];
  app->pane->screen = LIST;
  app->pane->module = RF_FLOOR;
  app->networked = 1;
  CHECK(list_top(app) == 44 && header_icon(app,0).y == 0);
  int pane_width = app->width;
  app->pane->roots=(RFRoots){.count=2,.ids={"gufo","astra"},.names={"GUFO","Astra"}};
  SDL_Rect frame;
  CHECK(!box_for(app,ELEM_COMPOSER,&frame) && box_for(app,ELEM_NEW_GOAL,&frame));
  activate_control(app,ELEM_NEW_GOAL);
  for (int width = 320; width <= 430; ++width) {
    app->width = width;
    SDL_Rect field = composer_box(app), button = queue_box(app), root;
    CHECK(box_for(app,ELEM_ROOT,&root) && field.y+field.h<=root.y && root.y+root.h<=button.y);
    CHECK(hit(app,root.x+3,root.y+3)==ELEM_ROOT);
    CHECK(button.x+button.w<=width);
  }
  app->width = pane_width;
  SDL_Rect goal_field = composer_box(app), goal = queue_box(app);
  CHECK(hit(app, goal_field.x, goal_field.y) == ELEM_COMPOSER);
  CHECK(!compose_ready(app));
  strcpy(app->pane->draft, "one\ntwo");
  activate_control(app,ELEM_ROOT);
  CHECK(app->pane->list_menu==ELEM_ROOT && menu_count(app->pane)==2);
  activate_control(app,ELEM_ROOT_OPTION+1);
  CHECK(app->pane->roots.selected==1 && !strcmp(app->pane->draft,"one\ntwo"));
  CHECK(hit(app, goal.x, goal.y) == ELEM_QUEUE);
  activate_control(app,ELEM_PRIORITY);
  activate_control(app,ELEM_ROOT_OPTION+2);
  activate_control(app,ELEM_GOAL_CANCEL);
  CHECK(!app->pane->goal_open && !compose_ready(app));
  activate_control(app,ELEM_NEW_GOAL);
  CHECK(app->pane->roots.priority==2 && !strcmp(app->pane->draft,"one\ntwo"));
  int saved_height=app->height;
  app->height=320;
  app->pane->roots.nroles=4;
  for (int i=0;i<4;++i) {
    RFThinkingRole *role=&app->pane->roots.roles[i];
    role->roots=2; role->supported=1u<<4; role->base=role->level=4;
  }
  CHECK(goal_layout(app).rows==7 && box_for(app,ELEM_GOAL_NEXT,&frame));
  for (int i=0;i<7;++i) goal_move(app,1);
  CHECK(box_for(app,ELEM_LEVEL+3,&frame) && frame.y+frame.h<=queue_box(app).y);
  app->pane->roots.selected=0;
  CHECK(goal_layout(app).rows==3);
  app->height=saved_height;
  app->pane->writing = 1;
  app->text_pane = app->pane;
  CHECK(editor_visible(app) && editor_frame(app).y == goal_field.y && queue_box(app).y == goal.y);
  activate_control(app,ELEM_GOAL_CANCEL);
  const int bar[]={ELEM_F_READ,ELEM_VIEW,ELEM_FIND,ELEM_NEW_GOAL};
  for (int width=320;width<=430;width++) {
    app->width=width;
    int end=0;
    for (int i=0;i<4;i++) {
      CHECK(box_for(app,bar[i],&frame) && frame.x>=end && frame.y>=footer_top(app));
      CHECK(frame.x+frame.w<=width && frame.y+frame.h<=app->height);
      CHECK(hit(app,frame.x+frame.w/2,frame.y+frame.h/2)==bar[i]);
      if (i>=2) CHECK(frame.w==44 && frame.h==44);
      end=frame.x+frame.w;
    }
  }
  app->width=pane_width;
  app->pane->search_on = 1;
  SDL_Rect search = search_box(app);
  int field = hit(app, search.x, search.y);
  CHECK(field == ELEM_SEARCH && field != ELEM_FIND);
  CHECK(box_for(app, field, &frame) && SDL_RectEquals(&frame, &search));
  SDL_Rect find_button;
  CHECK(box_for(app,ELEM_FIND,&find_button) && !box_for(app,ELEM_NEW_GOAL,&frame));
  pointer(app, 0, search.x, search.y, 1);
  pointer(app, 2, find_button.x, find_button.y, 1);
  CHECK(app->pane->search_on && app->pane->pop_id == ELEM_NONE);
  app->pane->search_on = 0;
  CHECK(box_for(app,ELEM_NEW_GOAL,&frame));
  app->pane->draft[0] = 0;
  app->pane->module = RF_MESS;
  CHECK(list_top(app)+list_height(app)==app->height);
  app->pane = &app->panes[DETAIL];
  app->pane->screen = DETAIL;
  app->pane->module = RF_MESS;
  CHECK(footer_top(app)==app->height);
  CHECK(!box_for(app,ELEM_COMPOSER,&frame) && !box_for(app,ELEM_QUEUE,&frame));
  SDL_Rect editor,send;
  app->pane->can_queue = 1;
  editor=composer_box(app); send=queue_box(app);
  CHECK(box_for(app, ELEM_PICKER, &frame) && frame.y == editor.y);
  SDL_Rect read;
  CHECK(!box_for(app, ELEM_MESS_READ, &read));
  strcpy(app->pane->read_target,"$one");
  CHECK(box_for(app, ELEM_MESS_READ, &read));
  CHECK(read.x+read.w<editor.x && editor.x+editor.w<frame.x && frame.x+frame.w<send.x);
  CHECK(hit(app,read.x+1,read.y+1) == ELEM_MESS_READ);
  app->pane->read_target[0] = 0;
  CHECK(hit(app,read.x+1,read.y+1) == ELEM_NONE);
  CHECK(editor.h==frame.h && send.w==36 && send.h==36);
  CHECK(detail_top(app) + area_height(app) <= composer_box(app).y);
  CHECK(hit(app, frame.x, frame.y) == ELEM_PICKER);
  app->pane->can_queue = 0;
  app->pane->module = RF_FLOOR;
  app->pane->session_detail = 1;
  CHECK(!box_for(app, ELEM_TOOL0, &frame) && !box_for(app, ELEM_TOOL0 + 2, &frame));
  CHECK(box_for(app, ELEM_TOOL0 + 3, &frame) && !box_for(app, ELEM_COMPOSER, &frame));
  CHECK(box_for(app, ELEM_TIER, &frame) && frame.h == 44 && frame.y == app->height-48);
  click(app, frame.x + 4, frame.y + 4);
  CHECK(app->pane->tier_open && !box_for(app, ELEM_ORDER, &frame));
  RFMenuItem choices[10]={{.title="Scope",.heading=1},{.title="Disabled",.disabled=1},
    {.title="One",.id=11},{.title="Two",.id=12}};
  RFMenu menu={.items=choices,.count=10,.mode=MENU_MULTIPLE};
  CHECK(!menu_choose(&menu,1) && !choices[1].checked);
  CHECK(menu_choose(&menu,2) && menu_choose(&menu,3));
  CHECK(choices[2].checked && choices[3].checked && !menu.dismiss);
  CHECK(menu_choose(&menu,2) && !choices[2].checked && choices[3].checked);
  menu.mode=MENU_SINGLE;
  CHECK(menu_choose(&menu,2) && choices[2].checked && !choices[3].checked && menu.dismiss);
  int focus=app->pane->menu_focus;
  CHECK(box_for(app,ELEM_TIER1,&frame));
  int menu_y=frame.y+12;
  pointer(app,0,frame.x+16,menu_y,0);
  pointer(app,1,frame.x+16,menu_y+25,0);
  pointer(app,2,frame.x+16,menu_y+25,0);
  CHECK(app->pane->tier_open && app->pane->presentation.touch.view.fling);
  CHECK(box_for(app,ELEM_TIER1,&frame) && frame.y+12>menu_y);
  layer_key(app,SDLK_DOWN);
  CHECK(app->pane->menu_focus==(focus+1)%4);
  for (int i = ELEM_TIER1; i <= ELEM_TIER4; ++i) CHECK(box_for(app, i, &frame) && frame.h>=44);
  CHECK(!box_for(app,ELEM_LIST_DISMISS,&frame));
  CHECK(hit(app,1,1)==ELEM_LIST_DISMISS);
  activate_control(app,hit(app,1,1));
  CHECK(!app->pane->tier_open);
  CHECK(!box_for(app, ELEM_ORDER, &frame));
  activate_control(app, ELEM_MORE);
  CHECK(box_for(app,ELEM_ORDER,&frame) && frame.h==46 && frame.x==12 && frame.w==app->width-24);
  SDL_Rect close_action;
  CHECK(box_for(app,ELEM_MENU_CLOSE,&close_action) && close_action.y+close_action.h==app->height-12);
  CHECK(hit(app,1,1)==ELEM_MENU_CLOSE);
  app->height=240;
  app->pane->can_wrap=app->pane->can_cancel=1;
  CHECK(!box_for(app,ELEM_TOOL0+2,&frame));
  CHECK(box_for(app,ELEM_MENU_CLOSE,&close_action) && close_action.y==182);
  layer_key(app,SDLK_PAGEDOWN);
  CHECK(box_for(app,ELEM_TOOL0+2,&frame) && frame.h==46 && frame.y+frame.h==close_action.y-8);
  CHECK(hit(app,frame.x+10,frame.y+10)==ELEM_TOOL0+2);
  CHECK(hit(app,close_action.x+10,close_action.y+10)==ELEM_MENU_CLOSE);
  CHECK(!box_for(app,ELEM_ORDER,&frame));
  app->height=saved_height;
  app->pane->can_wrap=app->pane->can_cancel=0;
  activate_control(app,ELEM_MENU_CLOSE);
  CHECK(box_for(app, ELEM_TOOL0 + 3, &frame) && frame.h >= 30);
  click(app, frame.x + 4, frame.y + 4);
  CHECK(app->pane->stats_open);
  activate_control(app, ELEM_STATCLOSE);
  app->pane->session_detail = 0;
  app->pane->module = RF_MESS;
  app->networked = 0;
  app->pane->image_sources=1;
  CHECK(box_for(app,ELEM_IMAGE_CANCEL,&close_action) && close_action.y+close_action.h==app->height-12);
  CHECK(box_for(app,ELEM_FILE,&frame) && frame.y+frame.h==close_action.y-8);
  CHECK(box_for(app,ELEM_LIBRARY,&frame) && frame.y==close_action.y-8-2*46);
  CHECK(hit(app,1,1)==ELEM_IMAGE_CANCEL);
  layer_key(app,SDLK_ESCAPE);
  CHECK(!app->pane->image_sources);
  editor=composer_box(app); send=queue_box(app);
  CHECK(hit(app, editor.x, editor.y) == ELEM_COMPOSER);
  CHECK(hit(app, send.x, send.y) == ELEM_NONE);
  strcpy(app->pane->draft, "test");
  CHECK(hit(app, send.x, send.y) == ELEM_QUEUE);
  app->pane->stats_open = 1;
  CHECK(hit(app, send.x, send.y) == ELEM_NONE);
  CHECK(!box_for(app, ELEM_QUEUE, &frame));
  SDL_Rect close = {app->width-80,0,72,NAV_BAR_H};
  CHECK(hit(app, close.x, close.y) == ELEM_STATCLOSE);
  CHECK(box_for(app, ELEM_STATCLOSE, &frame) && SDL_RectEquals(&frame, &close));
  app->pane->stats_open = 0;
  app->pane->draft[0] = 0;

  CHECK(rf_store_open(&app->store, ":memory:") == SQLITE_OK);
  CHECK(sqlite3_exec(app->store.db, "CREATE TRIGGER reject_send BEFORE INSERT ON outbox "
                     "BEGIN SELECT raise(ABORT,'fixture failure'); END", NULL, NULL, NULL) == SQLITE_OK);
  app->leaf = DETAIL;
  app->pane = &app->panes[DETAIL];
  app->pane->screen = DETAIL;
  app->pane->module = RF_MESS;
  app->pane->writing = 1;
  strcpy(app->pane->thread, "fixture");
  char text[TEXT_LIMIT + 1];
  memset(text, '"', TEXT_LIMIT - 3);
  memcpy(text + TEXT_LIMIT - 3, "雪", sizeof "雪");
  strcpy(app->pane->draft, text);
  SDL_SetWindowSize(app->window, 390, 1100);
  layout(app, app->window);
  SDL_RenderGetLogicalSize(app->renderer, &logical_w, &logical_h);
  CHECK(logical_w == 390 && logical_h == 1100);
  CHECK(app->pane->writing && !strcmp(app->pane->draft, text));
  SDL_Rect queue = queue_box(app);
  CHECK(queue.x + queue.w == logical_w - 4);
  click(app, queue.x + 1, queue.y + 1);
  CHECK(app->pane->writing && !strcmp(app->pane->draft, text) && app->pane->pending_n == 0);
  strcpy(app->pane->view_root, "quoted-root");
  CHECK(!compose_ready(app)); /* A hidden conversation composer must not send from a thread. */
  app->pane->view_root[0] = 0;
  CHECK(sqlite3_exec(app->store.db, "DROP TRIGGER reject_send", NULL, NULL, NULL) == SQLITE_OK);
  pointer(app, 0, queue.x, queue.y, 1);
  CHECK(app->pane->pressed == ELEM_QUEUE);
  pointer(app, 2, queue.x, queue.y, 1);
  CHECK(!app->pane->writing && !app->pane->draft[0] && app->pane->pending_n == 1);
  CHECK(!strcmp(app->pane->win_pending[0].text, text));
  char answer[6000];
  memset(answer, 'a', 3071);
  strcpy(answer + 3071, "雪\nfinal paragraph");
  CHECK(rf_store_entry(&app->store, RF_MESS, "fixture", "long", 10, "Ada", answer) == SQLITE_OK);
  refresh_detail(app);
  prepare_rows(app);
  CHECK(app->pane->win_n == 1 && strlen(app->pane->win_entries[0].text) == 3071);
  // @relation(RF-SW-TEST-HELM-DOC-007, scope=line, role=Test)
  CHECK(app->pane->lv.measured == 2 && app->pane->lv.offset[1] <= 300);
  CHECK(app->pane->documents[0].rows>8 || app->pane->documents[0].incomplete);
  app->pane->writing=1;
  start_text(app,composer_box(app));
  activate_control(app, ELEM_ROWS);
  CHECK(app->pane->reader.text && !strcmp(app->pane->reader.text, answer));
  advance_effects(app,SDL_GetTicks());
  // @relation(RF-SW-TEST-HELM-DOC-009, RF-SW-TEST-HELM-DOC-008, scope=range_start, role=Test)
  draw(app);
  for (int tap=0;tap<2;tap++) {
    route_pointer(app,0,32,READER_TOP+10,tap);
    route_pointer(app,2,32,READER_TOP+10,tap);
  }
  char *copied=SDL_GetClipboardText();
  CHECK(copied && !strcmp(copied,answer));
  SDL_free(copied);
  CHECK(SDL_SetClipboardText("unchanged")==0);
  route_pointer(app,0,32,READER_TOP+10,1);
  route_pointer(app,1,65,READER_TOP+10,1);
  route_pointer(app,2,65,READER_TOP+10,1);
  copied=SDL_GetClipboardText();
  CHECK(copied && !strcmp(copied,"unchanged"));
  SDL_free(copied);
  // @relation(RF-SW-TEST-HELM-DOC-009, RF-SW-TEST-HELM-DOC-008, scope=range_end)
  CHECK(dismiss_id(app->pane)==ELEM_CLOSE_TEXT);
  CHECK(box_for(app,ELEM_CLOSE_TEXT,&frame) && frame.y==0 && frame.h==NAV_BAR_H && frame.x>app->width/2);
  CHECK(READER_TOP==NAV_BAR_H+6);
  double behind=app->pane->lv.pos;
  wheel_at(app,100,0,-1);
  CHECK(app->pane->reader.scroll==44 && app->pane->lv.pos==behind);
  wheel_at(app,100,0,1);
  CHECK(!app->pane->reader.scroll);
  /* A real document drag must coast without moving the conversation.
   * Touching Done while coasting only catches it; the next tap closes. */
  route_pointer(app,0,100,300,0);
  route_pointer(app,1,100,260,0);
  route_pointer(app,2,100,260,0);
  RFTouch *reader_motion=&app->pane->presentation.touch;
  CHECK(reader_motion->view.fling && app->pane->reader.scroll==40);
  advance_effects(app,reader_motion->tick+16);
  CHECK(app->pane->reader.scroll>40 && app->pane->lv.pos==behind);
  route_pointer(app,0,frame.x+10,frame.y+10,0);
  route_pointer(app,2,frame.x+10,frame.y+10,0);
  CHECK(!reader_motion->view.fling && app->pane->reader.text);
  activate_control(app, ELEM_CLOSE_TEXT);
  CHECK(!app->pane->reader.text);
  advance_effects(app,SDL_GetTicks());
  CHECK(app->text_pane==app->pane && app->pane->writing);
  stop_text(app);
  // @relation(RF-SW-TEST-HELM-DOC-007, RF-SW-TEST-HELM-DOC-011, scope=range_start, role=Test)
  CHECK(sqlite3_exec(app->store.db,
    "INSERT INTO documents VALUES"
    "(1,'fixture','long','',-1,'rf-md-1','',1,'',0,'**One**◇two◇','[]','',''),"
    "(1,'fixture','long','',0,'rf-md-1','',1,'',0,'**One**','[]','',''),"
    "(1,'fixture','long','',1,'rf-md-1','',1,'',0,NULL,'[]','',''),"
    "(1,'fixture','long','',2,'rf-md-1','',1,'',0,'two','[]','',''),"
    "(1,'fixture','long','',3,'rf-md-1','',3,'',0,'','[]','','')",NULL,NULL,NULL)==SQLITE_OK);
  char flat[128];
  RFPartsOut out;
  rf_parts_init(&out,flat,sizeof flat);
  CHECK(!rf_parts_add_text(&out,"**One**") && !rf_parts_add_emoji(&out,"🍵",1) &&
        !rf_parts_add_text(&out,"two") && !rf_parts_add_emoji(&out,"🍵",0));
  CHECK(!rf_store_entry_meta(&app->store,RF_MESS,"fixture","long",1,0,"","","",0,flat,""));
  refresh_visible_detail(app);
  prepare_rows(app);
  RFMarkdown *inline_doc=&app->pane->documents[0];
  CHECK(inline_doc->rows==1 && !strcmp(rf_md_copy(inline_doc,0),"One🍵two🍵"));
  CHECK(inline_doc->runs[1].art==2 && !inline_doc->runs[3].art);
  activate_control(app,ELEM_ROWS);
  CHECK(!strcmp(rf_md_copy(&app->pane->reader.doc,0),"One🍵two🍵"));
  reader_close(&app->pane->reader);
  /* MESS padding and body share one gesture, even across a poll. */
  draw(app);
  int body_x=inline_doc->box.x+4,body_y=inline_doc->box.y+8;
  pointer(app,0,body_x,body_y,1);
  refresh_visible_detail(app);
  prepare_rows(app);
  draw(app);
  pointer(app,2,body_x,body_y,1);
  CHECK(app->pane->tap.serial && !app->pane->reader.text);
  document_tick(app,SDL_GetTicks()+500);
  CHECK(app->pane->reader.text);
  reader_close(&app->pane->reader);
  draw(app);
  int pad_x=inline_doc->box.x-6,pad_y=inline_doc->box.y+inline_doc->box.h+5;
  CHECK(hit(app,pad_x,pad_y)==ELEM_ROWS);
  for (int i=0;i<2;i++) {
    pointer(app,0,pad_x,pad_y,1); pointer(app,2,pad_x,pad_y,1);
    CHECK(!app->pane->reader.text);
  }
  document_tick(app,SDL_GetTicks()+500);
  CHECK(!app->pane->reader.text);
  copied=SDL_GetClipboardText();
  CHECK(copied && !strcmp(copied,"One🍵two🍵"));
  SDL_free(copied);
  /* Native idle loops may sleep after this frame. A delayed tap must
   * start the slide before the reader is painted, not on the next input. */
  app->animate_feedback=1;
  pointer(app,0,pad_x,pad_y,1); pointer(app,2,pad_x,pad_y,1);
  CHECK(!app->pane->reader.text && app->pane->tap.serial);
  document_tick(app,app->pane->tap.when+320);
  CHECK(!app->pane->reader.text && app->pane->tap.serial);
  app->pane->tap.when=SDL_GetTicks()-320-1;
  CHECK(advance(app,0)==1 && app->pane->reader.text);
  RFPresentation *slide=&app->pane->presentation;
  CHECK(slide->kind==PRESENT_TEXT && slide->moving && slide->offset==app->height);
  advance_effects(app,slide->start+339);
  CHECK(slide->moving);
  advance_effects(app,slide->start+340);
  CHECK(!slide->moving && !slide->offset);
  CHECK(box_for(app,ELEM_CLOSE_TEXT,&frame));
  int done_x=frame.x+frame.w/2,done_y=frame.y+frame.h/2;
  route_pointer(app,0,done_x,done_y,1); route_pointer(app,2,done_x,done_y,1);
  CHECK(slide->moving && slide->dismiss==ELEM_CLOSE_TEXT);
  advance_effects(app,slide->start+RF_DISMISS_MS);
  CHECK(!app->pane->reader.text && !slide->kind && !slide->moving);
  app->animate_feedback=0;
  /* A poll can land between the first post-Done click and the end of
   * the double-tap window. Only the unchanged message may still open. */
  for (int changed=0;changed<2;changed++) {
    draw(app);
    int x=inline_doc->box.x+4,y=inline_doc->box.y+8;
    CHECK(document_at(app,x,y)==inline_doc);
    pointer(app,0,x,y,1); pointer(app,2,x,y,1);
    CHECK(app->pane->tap.serial && !app->pane->reader.text);
    if (changed) CHECK(!sqlite3_exec(app->store.db,
      "UPDATE documents SET markdown='**New**' WHERE owner='fixture' AND slot=0",NULL,NULL,NULL));
    refresh_visible_detail(app);
    prepare_rows(app);
    /* The main loop ticks before the refreshed layout is painted. */
    document_tick(app,SDL_GetTicks()+500);
    draw(app);
    document_tick(app,SDL_GetTicks()+550);
    if (!changed) {
      CHECK(app->pane->reader.text && !strcmp(app->pane->reader.selection,"long"));
      reader_close(&app->pane->reader);
    } else CHECK(!app->pane->reader.text);
  }
  char literal[1600]="**raw** ";
  for (int i=0;i<500;i++) strcat(literal,"茶");
  CHECK(strlen(literal)>512);
  CHECK(!rf_store_entry(&app->store,RF_MESS,"fixture","long",10,"Ada",literal));
  show_quote(app,"long");
  CHECK(!strcmp(app->pane->reply_body,literal));
  CHECK(box_for(app,ELEM_QUOTE_TEXT,&frame));
  activate_control(app,ELEM_QUOTE_TEXT);
  reader_scroll(&app->pane->reader,app->width,app->height,0);
  CHECK(!strcmp(rf_md_copy(&app->pane->reader.doc,0),literal));
  activate_control(app,ELEM_CLOSE_TEXT);
  activate_control(app,ELEM_REPLYCLOSE);
  activate_control(app,ELEM_ROWS);
  CHECK(!sqlite3_exec(app->store.db,"DELETE FROM documents WHERE owner='fixture' AND slot>=0",NULL,NULL,NULL));
  CHECK(!rf_store_entry_meta(&app->store,RF_MESS,"fixture","long",1,0,"","","",0,"",""));
  refresh_visible_detail(app);
  CHECK(!strcmp(rf_md_copy(&app->pane->reader.doc,0),"One◇two◇"));
  CHECK(!rf_store_entry_meta(&app->store,RF_MESS,"fixture","long",1,1,"","","",0,"",""));
  refresh_visible_detail(app);
  CHECK(!app->pane->reader.text);
  CHECK(!rf_store_entry_meta(&app->store,RF_MESS,"fixture","long",1,0,"","","",0,"",""));
  CHECK(!sqlite3_exec(app->store.db,"DELETE FROM documents WHERE owner='fixture'",NULL,NULL,NULL));
  refresh_visible_detail(app);
  prepare_rows(app);
  // @relation(RF-SW-TEST-HELM-DOC-007, RF-SW-TEST-HELM-DOC-011, scope=range_end)
  SDL_Rect fit = chat_fit((SDL_Rect){0,0,240,240}, 800, 400);
  CHECK(fit.x == 0 && fit.y == 60 && fit.w == 240 && fit.h == 120);
  RFEntry *photo = &app->pane->win_entries[0];
  strcpy(photo->media_kind, "image"); photo->media_available = 1;
  activate_control(app, ELEM_ROWS);
  CHECK(!app_layer(app) && pane_layer(app->pane)==PRESENT_PHOTO);
  CHECK(!strcmp(app->pane->photo, "long") && !app->pane->reader.text);
  SDL_Event dismiss = {.type = SDL_KEYDOWN}; dismiss.key.keysym.sym = SDLK_ESCAPE;
  CHECK(input(app, app->window, &dismiss) && !app->pane->photo[0]);
  for (int i=0;i<97;i++) {
    RFPack pack={.kind="sticker",.imported=1};
    snprintf(pack.id,sizeof pack.id,"sticker-%03d",i);
    snprintf(pack.name,sizeof pack.name,"Test %03d",i);
    CHECK(rf_store_pack(&app->store,"fixture",&pack)==SQLITE_OK);
    RFPackAsset asset={0};
    snprintf(asset.id,sizeof asset.id,"sticker_%03d",i);
    snprintf(asset.name,sizeof asset.name,"Asset %03d",i);
    CHECK(rf_store_pack_asset(&app->store,"fixture","sticker-096",&asset)==SQLITE_OK);
    CHECK(rf_store_pack_asset(&app->store,"fixture",pack.id,&asset)==SQLITE_OK);
  }
  picker_open(app);
  CHECK(app->pane->picker_assets_n>=2 && app->pane->asset_section[1]==1);
  sheet_scroll(app,80000);
  int catalog_offset=app->pane->pack_first;
  CHECK(catalog_offset>RF_PAGE_MAX);
  CHECK(app->pane->picker_assets_n && !strcmp(app->pane->picker_assets[app->pane->picker_assets_n-1].name,"Asset 096"));
  activate_control(app,ELEM_EMOJI_TAB);
  CHECK(!app->pane->picker_assets_n && !app->pane->pack_first);
  activate_control(app,ELEM_STICKER_TAB);
  CHECK(app->pane->pack_first==catalog_offset && app->pane->picker_view==1);
  SDL_Rect small,large=sheet_bounds(app);
  sheet_resize(app,60);
  small=sheet_bounds(app);
  CHECK(small.h<large.h && small.y+small.h==app->height);
  sheet_resize(app,-60);
  CHECK(sheet_bounds(app).h==large.h);
  int multi=app->multi;
  app->multi=app->animate_feedback=1;
  RFPresentation *motion=&app->pane->presentation;
  *motion=(RFPresentation){.kind=PRESENT_PACKS};
  for (int expand=0;expand<=1;++expand) {
    int from=sheet_bounds(app).h,to=expand ? large.h : small.h;
    activate_control(app,ELEM_GRAB);
    CHECK(motion->moving && sheet_bounds(app).h==from);
    tick_presentation(app,motion,PRESENT_PACKS,motion->start+RF_RESIZE_MS/2);
    SDL_Rect mid=sheet_bounds(app);
    CHECK(abs(mid.h-to) == (int)round((large.h-small.h) * .125));
    CHECK(mid.h>small.h && mid.h<large.h && mid.y+mid.h==app->height && !motion->offset);
    tick_presentation(app,motion,PRESENT_PACKS,motion->start+RF_RESIZE_MS);
    SDL_Rect end=sheet_bounds(app);
    CHECK(!motion->moving && end.h==to && end.y+end.h==app->height);
  }
  app->multi=multi;
  app->animate_feedback=0;
  CHECK(rf_store_packs_clear(&app->store,"fixture")==SQLITE_OK);
  picker_refresh(app);
  CHECK(!app->pane->pack_first);
  CHECK(box_for(app,ELEM_PICKERCLOSE,&frame) && frame.x>app->width/2 && frame.h>=44);
  wheel_at(app,100,0,-3);
  CHECK(app->pane->lv.pos==behind);
  CHECK(input(app,app->window,&dismiss) && !app->pane->picker_view && app->leaf==DETAIL);
  app->pane->can_cancel=1;
  strcpy(app->pane->request_id,"fixture-goal");
  activate_control(app,ELEM_MORE);
  activate_control(app,ELEM_TOOL0+2);
  CHECK(!app_layer(app) && pane_layer(app->pane)==PRESENT_CANCEL && !app->pane->more_open);
  layer_key(app,SDLK_RETURN);
  CHECK(pane_layer(app->pane)==PRESENT_CANCEL);
  RFControls confirm={.find_id=ELEM_CANCEL_GOAL};
  confirmation(app,&confirm);
  CHECK(confirm.result==ELEM_CANCEL_GOAL);
  strcpy(app->pane->request_id,"replaced");
  confirm.result=0;
  confirmation(app,&confirm);
  CHECK(!confirm.result);
  CHECK(input(app,app->window,&dismiss) && !pane_layer(app->pane));
  app->pane->can_cancel=0;
  app->pane->request_id[0]=0;
  app->pane->reply_open=1;
  strcpy(app->pane->reply_body,"A short quote");
  CHECK(sheet_bounds(app).h<220);
  CHECK(input(app,app->window,&dismiss) && !app->pane->reply_open && app->leaf==DETAIL);
  strcpy(app->pane->draft, "keep this");
  app->pane->picker_view = 2;
  app->pane->picker_assets_n = 1;
  app->pane->image_mode=0;
  app->pane->asset_section[0]=0;
  app->pane->picker_packs[0].imported=1;
  strcpy(app->pane->picker_packs[0].kind, "sticker");
  strcpy(app->pane->picker_packs[0].id, "sticker-12345");
  strcpy(app->pane->picker_assets[0].id, "sticker_a");
  picker_attach(app, 0);
  CHECK(app->pane->artwork[0] && !strcmp(app->pane->draft, "keep this"));
  app->pane->artwork[0] = 0;
  draft_load(app);
  CHECK(app->pane->artwork[0] && !strcmp(app->pane->draft, "keep this"));
  activate_control(app, ELEM_PICKERCLEAR);
  draft_load(app);
  CHECK(!app->pane->artwork[0]);
  app->pane->picker_view = 2;
  strcpy(app->pane->picker_packs[0].kind, "emoji");
  strcpy(app->pane->picker_packs[0].id, "emoji-abc");
  app->pane->picker_assets_n = 1;
  strcpy(app->pane->picker_assets[0].id, "emoji_a");
  app->pane->image_mode=1;
  picker_attach(app,0);
  CHECK(app->pane->artwork[0] && !strcmp(app->pane->draft,"keep this"));
  activate_control(app,ELEM_PICKERCLEAR);
  app->pane->image_mode=0;
  app->pane->picker_view=2;
  picker_attach(app, 0);
  CHECK(!strcmp(app->pane->draft,"keep this◆"));
  app->pane->emoji_n = 0;
  draft_load(app);
  CHECK(app->pane->emoji_n == 1 && !strcmp(app->pane->emoji_tokens[0].asset, "emoji_a"));
  CHECK(app->pane->emoji_tokens[0].marker==10);
  draft_rebind(app->pane,"雪keep this◆",15);
  CHECK(app->pane->emoji_tokens[0].marker==13);
  strcpy(app->pane->draft,"雪keep this◆");
  draft_rebind(app->pane,"雪keep this",12);
  CHECK(!app->pane->emoji_n);
  app->pane->emoji_n = 0;
  app->pane->draft[0] = 0;
  CHECK(seed(&app->store) == SQLITE_OK);
  app->leaf = HOME;
  app->pane = &app->panes[HOME];
  SDL_SetWindowSize(app->window, 800, 440);
  layout(app, app->window);
  CHECK(app->multi && app->width == 399 && app->leaf == HOME);
  SDL_Rect sync_box;
  CHECK(!box_for(app,ELEM_SYNC,&sync_box));
  CHECK(footer_top(app)==app->height);
  app->networked=1;
  CHECK(box_for(app,ELEM_SYNC,&sync_box));
  int sx=pane_x(app,HOME)+sync_box.x+20;
  route_pointer(app,0,sx,32,1);
  route_pointer(app,2,sx,32,1);
  CHECK(app->sync_open);
  advance_effects(app,SDL_GetTicks());
  RFControls pinned_done={.find_id=ELEM_SYNC_CLOSE},pulled_done={.find_id=ELEM_SYNC_CLOSE};
  sync_dialog(app,&pinned_done);
  RFControls blank={.x=400,.y=300};
  sync_dialog(app,&blank);
  CHECK(!blank.result);
  route_pointer(app,0,400,300,0);
  route_pointer(app,1,400,350,0);
  route_pointer(app,2,400,350,0);
  CHECK(app->overlay.touch.view.pos<0 && app->overlay.touch.view.fling);
  sync_dialog(app,&pulled_done);
  CHECK(SDL_RectEquals(&pinned_done.frame,&pulled_done.frame) && pinned_done.frame.h==NAV_BAR_H);
  Uint32 released=SDL_GetTicks();
  for (int i=1;i<=120;i++) advance_effects(app,released+16*i);
  CHECK(!app->overlay.touch.view.fling && app->overlay.touch.view.pos==0 && app->sync_open);
  RFControls done={.find_id=ELEM_SYNC_CLOSE};
  sync_dialog(app,&done);
  CHECK(done.result==ELEM_SYNC_CLOSE && done.frame.x>app->viewport_w/2 && done.frame.y>=0);
  CHECK(SDL_RectEquals(&done.frame,&pinned_done.frame));
  draw(app);
  route_pointer(app,0,400,140,1);
  route_pointer(app,2,400,140,1);
  CHECK(app->sync_open && app->leaf==HOME);
  SDL_Event escape={.type=SDL_KEYDOWN};
  escape.key.keysym.sym=SDLK_ESCAPE;
  CHECK(input(app,app->window,&escape) && !app->sync_open);
  route_pointer(app,0,400,160,0);
  route_pointer(app,1,400,120,0);
  route_pointer(app,2,400,120,0);
  CHECK(app->leaf==HOME && app->panes[HOME].presentation.touch.shift>0);
  Uint32 home_tick=SDL_GetTicks();
  for (int i=1;i<=120;i++) advance_effects(app,home_tick+16*i);
  CHECK(!app->panes[HOME].presentation.touch.shift);
  CHECK(footer_top(app)==app->height);
  SDL_Rect pill=toast_box(app);
  CHECK(pill.h==52 && pill.w<=360 && pill.w<=app->width-24);
  CHECK(pill.x==(app->width-pill.w)/2 && pill.y+pill.h/2==app->height*4/5);
  app->pane->notice="Operation complete";
  for (int copy=0;copy<2;copy++) {
    app->pane->copy_result=copy ? "Copied" : NULL;
    draw(app);
    SDL_Rect edge={pane_x(app,HOME)+pill.x+3,pill.y,1,pill.h};
    SDL_Color strip[52];
    CHECK(!SDL_RenderReadPixels(app->renderer,&edge,SDL_PIXELFORMAT_RGBA32,strip,sizeof strip[0]));
    CHECK(strip[0].r!=app->theme->ink.r && strip[51].r!=app->theme->ink.r);
    CHECK(strip[26].r==app->theme->ink.r);
  }
  app->pane->copy_result=NULL;
  CHECK(app->pane->toast_until);
  advance_effects(app,app->pane->toast_until);
  CHECK(!app->pane->toast_until && app->dirty);
  app->pane->notice=NULL;
  app->networked=0;
  app->animate_feedback=1;
  CHECK(saved_theme(app) == &rf_after_hours);
  activate_control(app, ELEM_FINISH);
  CHECK(app->theme == &rf_cleanroom && saved_theme(app) == &rf_cleanroom);
  CHECK(app->theme->ink.r < app->theme->soot.r);
  draw(app);
  CHECK(app->factory.texture != NULL);
  activate_control(app, ELEM_FINISH);
  CHECK(saved_theme(app) == &rf_after_hours);
  CHECK(pane_x(app, HOME) == 200 && !pane_at(app, 199));
  CHECK(pane_at(app, 200) == app->pane && !pane_at(app, 600));
  CHECK(app->factory_moving);
  advance_effects(app, app->factory_start + 4600);
  CHECK(!app->factory_moving);
  draw(app);
  SDL_Rect scan = { pane_x(app,HOME)+app->width-21, 220, 21, 1 };
  SDL_Color pixels[21];
  CHECK(!SDL_RenderReadPixels(app->renderer, &scan, SDL_PIXELFORMAT_RGBA32, pixels, sizeof pixels));
  /* Neither the old lift rail nor an orphan divider belongs on solo home. */
  CHECK(pixels[0].r == app->theme->soot.r && pixels[20].r == app->theme->soot.r);
  SDL_Rect mess = card_box(app, 0);
  /* A previous Mail request abandoned via the wide Home pane must not
   * disable a new workspace menu when its result arrives late. */
  app->mail_pending = &app->panes[WORKSPACE_DEPTH];
  app->mail_pending->mail.loading = 1;
  mess.x += pane_x(app, HOME);
  route_pointer(app, 0, mess.x + 4, mess.y + 4, 1);
  route_pointer(app, 2, mess.x + 4, mess.y + 4, 1);
  CHECK(app->leaf == LIST && app->offset == 0);
  CHECK(list_top(app) == 44);
  CHECK(hit(app,app->width-30,30) == ELEM_BACK);
  /* Its controls travel with the new pane, initially outside the viewport. */
  CHECK(hit(app,app->width-76,30) == ELEM_FINISH);
  CHECK(!pane_at(app,pane_x(app,LIST)+app->width-76));
  CHECK(pane_x(app, HOME) == 200);
  advance_effects(app,app->enter_started+130);
  CHECK(pane_x(app, HOME) > 0 && pane_x(app, HOME) < 200);
  CHECK(pane_at(app,pane_x(app,LIST)+5) == app->pane);
  draw(app);
  scan.x = pane_x(app,LIST)-1;
  CHECK(!pane_at(app,scan.x));
  CHECK(!SDL_RenderReadPixels(app->renderer, &scan, SDL_PIXELFORMAT_RGBA32, pixels, sizeof pixels));
  CHECK(pixels[0].r == app->theme->edge.r);
  advance_effects(app,app->enter_started+600);
  CHECK(pane_x(app, HOME) == 0 && pane_x(app, LIST) == 400);
  CHECK(hit(app,app->width-76,30) == ELEM_FINISH);
  app->pane=&app->panes[HOME];
  CHECK(hit(app,app->width-30,30) != ELEM_FINISH);
  app->pane=&app->panes[LIST];
  CHECK(app->pane->count == 4);
  /* Hover covers both gutters without painting over the pane divider. */
  int row_y = list_top(app) + 15;
  app->pane->hover = ELEM_ROWS;
  draw(app);
  SDL_Color strip[399];
  SDL_Rect line_scan = {pane_x(app,LIST), row_y, app->width, 1};
  CHECK(!SDL_RenderReadPixels(app->renderer,&line_scan,SDL_PIXELFORMAT_RGBA32,strip,sizeof strip));
  CHECK(strip[0].r == app->theme->plate.r && strip[398].r == app->theme->plate.r);
  CHECK(pane_at(app,398)==&app->panes[HOME] && !pane_at(app,399) && pane_at(app,400)==app->pane);
  CHECK(hit(app,0,row_y) == ELEM_ROWS && hit(app,398,row_y) == ELEM_ROWS);
  CHECK(hit(app,-1,row_y) == ELEM_NONE && hit(app,399,row_y) == ELEM_NONE);
  app->pane->hover = ELEM_NONE;
  CHECK(rf_store_pref_set(&app->store,"mess.service","messages")==SQLITE_OK);
  activate_control(app,ELEM_ROWS+1);
  CHECK(app->pane->workspace==CHAT_LIST && !strcmp(app->pane->service,"line") && app->pane->count>0);
  refresh_list(app);
  CHECK(!strcmp(app->pane->service,"line"));
  activate_control(app,ELEM_BACK);
  activate_control(app,ELEM_ROWS+2);
  CHECK(app->pane->workspace==CHAT_LIST && !strcmp(app->pane->service,"messages") && app->pane->count>0);
  activate_control(app,ELEM_BACK);
  activate_control(app, ELEM_ROWS + 3);
  CHECK(app->leaf == WORKSPACE_DEPTH && app->pane->count == 1 && !app->mail_pending);
  CHECK(app->panes[LIST].workspace == MESS_MENU && app->panes[LIST].count == 4);
  for (int i=WORKSPACE_DEPTH;i<READER_DEPTH;++i) {
    Pane *parent=app->pane;
    RFMailView *m=&parent->mail;
    m->status=NULL;
    m->count=m->capacity=2;
    m->rows=calloc(2,sizeof *m->rows);
    CHECK(m->rows);
    parent->count=2;
    strcpy(m->rows[0].id,"first"); strcpy(m->rows[1].id,"second");
    strcpy(m->rows[0].title,"Unread letter"); m->rows[0].unread=1;
    strcpy(m->rows[1].title,"Read letter");
    advance_effects(app,app->enter_started+600);
    CHECK(pane_at(app,420)==parent);
    if (parent->workspace == MAIL_LIST) {
      for (int row = 0; row < 2; ++row) {
        parent->hover = ELEM_ROWS + row;
        draw(app);
        line_scan.x = pane_x(app,i);
        line_scan.y = row_y + row * row_height(app);
        CHECK(!SDL_RenderReadPixels(app->renderer,&line_scan,SDL_PIXELFORMAT_RGBA32,strip,sizeof strip));
        SDL_Color bg = row ? app->theme->plate : app->theme->edge;
        SDL_Color leading = row ? bg : app->theme->brass;
        for (int x=0;x<4;++x) CHECK(!memcmp(&strip[x],&leading,sizeof leading));
        CHECK(!memcmp(&strip[4],&bg,sizeof bg) && !memcmp(&strip[398],&bg,sizeof bg));
      }
      /* Leaving the unread row must not shrink its background into the text inset. */
      parent->hover = ELEM_NONE;
      draw(app);
      line_scan.y = row_y;
      CHECK(!SDL_RenderReadPixels(app->renderer,&line_scan,SDL_PIXELFORMAT_RGBA32,strip,sizeof strip));
      SDL_Color unread = strip[385];
      CHECK(memcmp(&unread,&app->theme->soot,sizeof unread));
      CHECK(!memcmp(&strip[0],&app->theme->brass,sizeof unread));
      CHECK(!memcmp(&strip[4],&unread,sizeof unread) && !memcmp(&strip[398],&unread,sizeof unread));
    }
    route_pointer(app,0,488,list_top(app)+15,1);
    route_pointer(app,2,488,list_top(app)+15,1);
    CHECK(app->leaf==i+1 && app->pane==parent+1 && parent->count==2);
  }
  advance_effects(app,app->enter_started+600);
  CHECK(app->pane->workspace==MAIL_READ && !app->pane->reader.text);
  mail_document_open(app->pane,app->width,"A subject","2026-12-27  sender@example.org","Hello  \n日本語",RF_DOC_READY);
  CHECK(app->pane->count==5 && !app->pane->mail.status);
  CHECK(!strcmp(workspace_title(app->pane),"A subject"));
  {
    char long_name[RF_TITLE_SIZE+24],bounded[RF_TITLE_SIZE];
    memset(long_name,'a',RF_TITLE_SIZE-5);
    strcpy(long_name+RF_TITLE_SIZE-5,"é👩‍💻");
    heading_copy(bounded,long_name);
    CHECK(!strcmp(bounded+RF_TITLE_SIZE-5,"…"));
  }
  mail_document_open(app->pane,app->width,"","Sender","Retained body",RF_DOC_STALE);
  CHECK(!strcmp(workspace_title(app->pane),"(No subject)"));
  CHECK(!strcmp(app->pane->mail.document.doc->text,"Retained body"));
  // @relation(RF-SW-TEST-HELM-DOC-009, RF-SW-TEST-HELM-DOC-010, scope=range_start, role=Test)
  mail_document_open(app->pane,app->width,"**Subject**","Sender",
    "Before [linked text in the middle of a wrapped paragraph](https://example.invalid/guide) after",RF_DOC_READY);
  draw(app);
  RFMarkdown *letter=app->pane->mail.document.doc;
  int linked=0;
  for (int j=0;j<letter->count;j++) if (letter->runs[j].url) {
    RFMarkdownRun run=letter->runs[j];
    int x=letter->box.x+run.x+2,y=letter->box.y+run.row*RF_MD_LINE+6;
    CHECK(document_at(app,x,y)==letter);
    pointer(app,0,x,y,1); pointer(app,2,x,y,1);
    CHECK(opened==linked);
    document_tick(app,SDL_GetTicks()+500);
    CHECK(opened==++linked);
    deny_copy=1;
    for (int k=0;k<2;k++) { pointer(app,0,x,y,1); pointer(app,2,x,y,1); }
    document_tick(app,SDL_GetTicks()+500);
    CHECK(opened==linked && app->pane->copy_result && !strcmp(app->pane->copy_result,"Copy failed"));
    deny_copy=0;
  }
  CHECK(linked>=2);
  // @relation(RF-SW-TEST-HELM-DOC-005, RF-SW-TEST-HELM-DOC-006, scope=range_start, role=Test)
  mail_document_open(app->pane,app->width,"Title","From",
    "```\nABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789\n```\n\n"
    "|One|Two|Three|Four|Five|\n|---|---|---|---|---|\n|1|2|3|4|5|",RF_DOC_READY);
  draw(app);
  letter=app->pane->mail.document.doc;
  CHECK(letter->nblocks==2 && letter->blocks[0].overflow>0 && letter->blocks[1].overflow>0);
  int origin=pane_x(app,app->leaf), strip_before=app->offset;
  for (int i=0;i<2;i++) {
    int y=letter->box.y+letter->blocks[i].row*RF_MD_LINE+8;
    route_pointer(app,0,origin+200,y,1);
    route_pointer(app,1,origin+120,y,1);
    route_pointer(app,2,origin+120,y,1);
    CHECK(letter->blocks[i].pan==80 && !app->pane->tap.serial && app->offset==strip_before);
    CHECK(letter->blocks[1-i].pan==(i ? 80 : 0));
  }
  // @relation(RF-SW-TEST-HELM-DOC-005, RF-SW-TEST-HELM-DOC-006, scope=range_end)
  mail_document_open(app->pane,app->width,"Title","From",answer,RF_DOC_READY);
  app->pane->lv.pos=400;
  mail_document_open(app->pane,app->width,"Title","From",answer,RF_DOC_READY);
  CHECK(app->pane->lv.pos==400);
  // @relation(RF-SW-TEST-HELM-DOC-009, RF-SW-TEST-HELM-DOC-010, scope=range_end)
  CHECK(hit(app,app->width-30,30)==ELEM_BACK && hit(app,100,100)==ELEM_NONE);
  CHECK(pane_at(app,25)==&app->panes[READER_DEPTH-1]);
  draw(app);
  route_pointer(app,0,90,list_top(app)+75,1);
  route_pointer(app,2,90,list_top(app)+75,1);
  CHECK(app->leaf==READER_DEPTH && !strcmp(app->pane->mail.query.key,"second"));
  activate_control(app,ELEM_BACK);
  CHECK(app->leaf==READER_DEPTH-1 && app->pane->workspace==MAIL_LIST);
  for (int i=READER_DEPTH-1;i>=WORKSPACE_DEPTH;--i) {
    free(app->pane->mail.rows); app->pane->mail.rows=NULL;
    app->pane->mail.count=0; app->pane->count=0;
    if (i>WORKSPACE_DEPTH) activate_control(app,ELEM_BACK);
  }
  activate_control(app, ELEM_BACK);
  CHECK(app->leaf == LIST && app->pane->count == 4);
  activate_control(app, ELEM_ROWS);
  CHECK(app->pane->count > 2 && !*app->pane->service);
  CHECK(app->leaf==WORKSPACE_DEPTH && app->panes[LIST].workspace==MESS_MENU && app->panes[LIST].count==4);
  SDL_SetWindowSize(app->window, 1200, 740);
  layout(app,app->window);
  CHECK(pane_at(app,100)==&app->panes[HOME] && pane_at(app,500)==&app->panes[LIST]);
  CHECK(pane_at(app,900)==app->pane && app->pane->workspace==CHAT_LIST);
  activate_control(app, ELEM_BACK);
  CHECK(app->leaf == LIST && app->pane->count == 4);
  activate_control(app, ELEM_ROWS);
  /* iPhone 5: visible rows plus overscan exceed the store page limit. */
  SDL_SetWindowSize(app->window, 640, 1136);
  layout(app, app->window);
  prepare_rows(app);
  CHECK(app->pane->win_n > 0 && app->pane->win_n <= RF_PAGE_MAX);
  SDL_SetWindowSize(app->window, 800, 440);
  layout(app, app->window);
  CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  route_pointer(app, 0, 435, list_top(app) + 15, 1);
  route_pointer(app, 2, 435, list_top(app) + 15, 1);
  CHECK(app->leaf == CHAT_DEPTH && app->offset == 799 && app->pane->thread[0]);
  CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  app->pane->lv.pos = 188;
  prepare_rows(app);
  double before_prepend = app->pane->lv.pos;
  CHECK(rf_store_entry(&app->store, RF_MESS, app->pane->thread, "oldest", -1, "A", "old") == SQLITE_OK);
  refresh_visible_detail(app);
  CHECK(app->pane->lv.pos == before_prepend + 86);
  prepare_rows(app);
  double anchored = app->pane->lv.pos;
  CHECK(anchored > before_prepend);
  // @relation(RF-SW-TEST-HELM-DOC-007, scope=range_start, role=Test)
  char selected[RF_ID_SIZE];
  save_anchor(app->pane,selected);
  activate_control(app,ELEM_ROWS+(int)reading_position(app,selected));
  CHECK(app->pane->reader.text && !strcmp(app->pane->reader.selection,selected));
  CHECK(rf_store_entry(&app->store, RF_MESS, app->pane->thread, "latest", INT64_MAX, "A", "new") == SQLITE_OK);
  refresh_visible_detail(app);
  prepare_rows(app);
  CHECK(app->pane->lv.pos == anchored);
  CHECK(app->pane->reader.text && !strcmp(app->pane->reader.selection,selected));
  activate_control(app,ELEM_CLOSE_TEXT);
  // @relation(RF-SW-TEST-HELM-DOC-007, scope=range_end)
  char reading[RF_ID_SIZE], reopened[RF_ID_SIZE];
  save_anchor(app->pane, reading);
  CHECK(*reading);
  /* Move an event from before to after the viewport without changing count. */
  CHECK(rf_store_entry(&app->store, RF_MESS, app->pane->thread, "oldest", INT64_MAX - 1, "A", "moved") == SQLITE_OK);
  refresh_visible_detail(app);
  prepare_rows(app);
  save_anchor(app->pane, reopened);
  CHECK(!strcmp(reading, reopened));
  SDL_SetWindowSize(app->window, 780, 450);
  layout(app, app->window);
  prepare_rows(app);
  save_anchor(app->pane, reopened);
  CHECK(!strcmp(reading, reopened));
  SDL_SetWindowSize(app->window, 800, 440);
  layout(app, app->window);
  prepare_rows(app);
  anchored = app->pane->lv.pos;
  remember_reading(app);
  rf_list_reset(&app->pane->lv);
  open_detail(app);
  prepare_rows(app);
  save_anchor(app->pane, reopened);
  CHECK(!strcmp(reading, reopened) && app->pane->lv.pos == anchored);
  /* Returning from replies must use the measured parent row and inset,
   * not reinterpret the old pixel position as uniform 86-point rows. */
  strcpy(app->pane->reply_root, "quoted-root");
  open_thread(app);
  prepare_rows(app);
  activate_control(app, ELEM_BACK);
  prepare_rows(app);
  save_anchor(app->pane, reopened);
  CHECK(!strcmp(reading, reopened) && app->pane->lv.pos == anchored);
  /* If the anchor itself disappears, keep its successor at the same inset. */
  int current = (int)(app->pane->count - 1 - rf_list_index(&app->pane->lv, (int)anchored, 86) - app->pane->win_first);
  CHECK(current > 0 && current < app->pane->win_n);
  char successor[RF_ID_SIZE];
  strcpy(successor, app->pane->win_entries[current - 1].id);
  char *remove = sqlite3_mprintf("DELETE FROM entries WHERE thread=%Q AND id=%Q", app->pane->thread, reading);
  CHECK(remove && sqlite3_exec(app->store.db, remove, NULL, NULL, NULL) == SQLITE_OK);
  sqlite3_free(remove);
  CHECK(rf_store_entry(&app->store, RF_MESS, app->pane->thread, "new-old", -2, "A", "older") == SQLITE_OK);
  refresh_visible_detail(app);
  prepare_rows(app);
  save_anchor(app->pane, reopened);
  CHECK(!strcmp(successor, reopened));
  int list_y = list_top(app) + 15;
  RFListView *list = &app->panes[WORKSPACE_DEPTH].lv, *history = &app->panes[CHAT_DEPTH].lv;
  CHECK(!list->bar && !history->bar);
  /* A press and normal click jitter must not flash the scroll indicator. */
  route_pointer(app,0,40,list_y,1);
  CHECK(app->panes[WORKSPACE_DEPTH].down);
  advance(app,0);
  CHECK(!list->bar && !history->bar);
  route_pointer(app,1,40,list_y-2,1);
  advance(app,0);
  CHECK(!list->bar);
  route_pointer(app,1,40,list_y-12,1);
  advance(app,0);
  CHECK(list->bar && !history->bar);
  route_pointer(app,2,40,list_y-12,1);
  rf_list_press(list,list->pos,SDL_GetTicks());
  rf_list_bar_tick(list,0,0);
  rf_list_bar_tick(list,0,1000);
  CHECK(!list->bar);
  wheel_at(app, 40, 0, -2);
  CHECK(list->pos > 0 && list->bar && !history->bar);
  unsigned tick = SDL_GetTicks();
  rf_list_bar_tick(list, 0, tick);
  rf_list_bar_tick(list, 0, tick + 1000);
  CHECK(!list->bar);
  wheel_at(app, app->width + 40, 0, 1);
  CHECK(history->bar && !list->bar);
  double list_pos = list->pos;
  route_pointer(app, 0, 185, list_y, 1);
  route_pointer(app, 1, 355, list_y, 1);
  route_pointer(app, 2, 355, list_y, 1);
  CHECK(app->offset == 629 && list->pos == list_pos && app->leaf == CHAT_DEPTH);
  char first_thread[RF_ID_SIZE];
  strcpy(first_thread, app->pane->thread);
  strcpy(app->pane->draft, "save on sibling navigation");
  CHECK(sqlite3_exec(app->store.db, "CREATE TRIGGER full BEFORE INSERT ON drafts BEGIN SELECT RAISE(ABORT,'full'); END", NULL, NULL, NULL) == SQLITE_OK);
  CHECK(!queue_draft(app));
  go(app, WORKSPACE_DEPTH);
  CHECK(app->leaf == CHAT_DEPTH && app->pane->notice && !strcmp(app->pane->draft, "save on sibling navigation"));
  CHECK(sqlite3_exec(app->store.db, "DROP TRIGGER full", NULL, NULL, NULL) == SQLITE_OK);
  int x = pane_x(app,WORKSPACE_DEPTH) + 40;
  route_pointer(app, 0, x, list_y + 60, 1);
  route_pointer(app, 2, x, list_y + 60, 1);
  CHECK(app->leaf == CHAT_DEPTH && strcmp(first_thread, app->pane->thread));
  char saved[RF_TEXT_SIZE];
  CHECK(rf_store_draft_get(&app->store, RF_MESS, first_thread, saved, sizeof saved) == SQLITE_OK);
  CHECK(!strcmp(saved, "save on sibling navigation") && !app->pane->draft[0]);
  CHECK(app->offset == 799 && list->pos == list_pos);
  SDL_Event key = { .key = { .type = SDL_KEYDOWN, .keysym = { .sym = SDLK_LEFT } } };
  CHECK(input(app, app->window, &key) && app->offset == 399 && app->leaf == CHAT_DEPTH);
  key.key.keysym.sym = SDLK_RIGHT;
  CHECK(input(app, app->window, &key) && app->offset == 799 && app->leaf == CHAT_DEPTH);
  SDL_Rect compose = composer_box(app);
  x = pane_x(app, CHAT_DEPTH) + compose.x + 5;
  route_pointer(app, 0, x, compose.y + 5, 1);
  route_pointer(app, 2, x, compose.y + 5, 1);
  const char *draft = "keep this on resize";
  CHECK(app->text_pane == app->pane && editor_input(app, draft, strlen(draft), 0));
  /* Native controls are the only source of edits, even if SDL echoes keys. */
  SDL_Event echo = { .text = { .type = SDL_TEXTINPUT, .text = "雪" } };
  CHECK(input(app, app->window, &echo) && !strcmp(app->pane->draft, draft));
  SDL_Event ime = {.edit = {.type = SDL_TEXTEDITING, .text = "かな"}};
  CHECK(input(app, app->window, &ime) && compose_ready(app));
  key.key.keysym.sym = SDLK_BACKSPACE;
  CHECK(input(app, app->window, &key) && !strcmp(app->pane->draft, draft));
  key.key.keysym.sym = SDLK_RETURN;
  CHECK(input(app, app->window, &key) && !strcmp(app->pane->draft, draft));
  RFReader reader = {.text = "か\u3099👩‍💻A"};
  reader_scroll(&reader,64,110,0);
  CHECK(reader.doc.rows>=2);
  for (int i=0;i<reader.doc.count;i++) {
    ptrdiff_t off=reader.doc.runs[i].text-reader.doc.text;
    CHECK(!off || off==6 || off==17);
  }
  rf_markdown_clear(&reader.doc);
  RFSend outgoing = {.art_n = 1, .art = {{.sticker = 1}}};
  CHECK(chat_art_height(NULL, &outgoing) == 132);
  outgoing.art[0].sticker = 0;
  ChatFlow inline_only = {.limit = 100};
  chat_flow(&inline_only, NULL, &outgoing, "");
  CHECK(inline_only.used == 23 && !chat_art_height(NULL, &outgoing));
  outgoing.art[0].byte = 4;
  ChatFlow embedded = {.limit = 40};
  chat_flow(&embedded, NULL, &outgoing, "🎉雪");
  CHECK(embedded.line == 1 && embedded.widest == 39 && embedded.used == 16);
  ChatFlow mixed = {.limit = 32};
  chat_text(&mixed, "ABか\u3099雪", strlen("ABか\u3099雪"));
  CHECK(mixed.line == 1 && mixed.used == 32);
  CHECK(text_cluster("🇯🇵A", strlen("🇯🇵A")) == strlen("🇯🇵"));
  SDL_SetWindowSize(app->window, 1180, 740);
  layout(app, app->window);
  CHECK(app->offset == 391 && app->width == 392 && pane_x(app, LIST) == 2);
  SDL_SetWindowSize(app->window, 1370, 740);
  layout(app, app->window);
  CHECK(app->multi && app->offset == 393 && pane_x(app, LIST) == 48);
  CHECK(pane_at(app, pane_x(app,CHAT_DEPTH) + 20) == app->pane);
  CHECK(hit(app,app->width-76,30) == ELEM_FINISH);
  CHECK(hit(app,app->width-30,30) == ELEM_BACK);
  CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  SDL_SetWindowSize(app->window, 719, 740);
  layout(app, app->window);
  CHECK(!app->multi && app->width == 719 && app->leaf == CHAT_DEPTH);
  CHECK(hit(app, 1, 1) == ELEM_BACK && hit(app, 43, 43) == ELEM_BACK);
  CHECK(hit(app, 22, 44) != ELEM_BACK);
  CHECK(app->text_pane == app->pane && !strcmp(app->pane->draft, "keep this on resize"));
  SDL_SetWindowSize(app->window, 390, 740);
  layout(app, app->window);
  CHECK(!app->multi && app->leaf == CHAT_DEPTH && !strcmp(app->pane->draft, "keep this on resize"));
  /* A docked native keyboard reduces usable height, not the SDL surface or
   * the coordinate system of the touch events coming from that surface. */
  app->keyboard_fraction = 260.0 / 740;
  app->editor_fraction = 148.0 / 740;
  layout(app, app->window);
  CHECK(app->viewport_h == 740 && app->height == 480);
  /* A short pane must not leave pixels from an earlier frame underneath. */
  SDL_Rect edge = {389,739,1,1};
  SDL_Color pixel;
  rf_fill(app->renderer, edge, (SDL_Color){255,0,255,255});
  draw(app);
  CHECK(!SDL_RenderReadPixels(app->renderer,&edge,SDL_PIXELFORMAT_RGBA32,&pixel,sizeof pixel));
  CHECK(pixel.r == app->theme->soot.r && pixel.g == app->theme->soot.g && pixel.b == app->theme->soot.b);
  CHECK(editor_input(app, NULL, 0, 1) && !compose_ready(app));
  CHECK(!strcmp(app->pane->draft, "keep this on resize"));
  const char *native = "first\n日本語";
  CHECK(editor_input(app, native, strlen(native), 0) && compose_ready(app));
  CHECK(!strcmp(app->pane->draft, native));
  CHECK(!editor_input(app, native, TEXT_LIMIT + 1, 0) && !strcmp(app->pane->draft, native));
  advance_effects(app,SDL_GetTicks());
  advance_effects(app,SDL_GetTicks()+400);
  SDL_Rect raised=composer_box(app),button=queue_box(app);
  CHECK(raised.h == 104 && button.h == 36 && button.y==raised.y);
  CHECK(raised.y + raised.h <= 480 && button.y + button.h <= 480);
  CHECK(hit(app, button.x + 2, button.y + 2) == ELEM_QUEUE);
  app->keyboard_fraction = 0;
  layout(app, app->window);
  CHECK(app->height == 740 && composer_box(app).y + composer_box(app).h == raised.y + raised.h + 260);
  route_pointer(app, 0, 30, 27, 1);
  route_pointer(app, 2, 30, 27, 1);
  CHECK(app->leaf == WORKSPACE_DEPTH && app->pane->lv.pos == list_pos);
  activate_control(app,ELEM_BACK);
  CHECK(app->leaf==LIST && app->pane->workspace==MESS_MENU);
  activate_control(app,ELEM_BACK);
  app->networked = 1;
  activate_control(app,ELEM_FLOOR);
  CHECK(app->leaf==LIST && app->pane->workspace==FLOOR_MENU);
  activate_control(app,ELEM_ROWS+1);
  CHECK(app->leaf==WORKSPACE_DEPTH && sessions_mode(app));
  app->pane->q = (RFSessionQuery){0};
  /* Retina: the drawable spans the screen, the content starts below the
   * status bar. The same touch must reach the same row with a keyboard. */
  SDL_SetWindowSize(app->window,320,568);
  layout_surface(app,320,568,20);
  SDL_Rect content;
  SDL_RenderGetViewport(app->renderer,&content);
  CHECK(content.y==20 && content.h==548 && app->height==548);
  SDL_Event finger={.type=SDL_FINGERDOWN};
  finger.tfinger.x=580.f/640;
  /* SDL normalizes to the viewport, excluding the 40 backing pixels of bar. */
  finger.tfinger.y=1010.f/1096;
  input(app,app->window,&finger);
  CHECK(app->pane->y_down==505 && app->pane->pressed==ELEM_NEW_GOAL);
  finger.type=SDL_FINGERUP;
  finger.tfinger.x=330.f/640;
  finger.tfinger.y=1050.f/1096;
  input(app,app->window,&finger);
  CHECK(!app->pane->goal_open);
  finger.type=SDL_FINGERDOWN;
  input(app,app->window,&finger);
  CHECK(app->pane->y_down==525 && app->pane->pressed==ELEM_VIEW);
  finger.type=SDL_FINGERUP;
  finger.tfinger.x=580.f/640;
  finger.tfinger.y=1010.f/1096;
  input(app,app->window,&finger);
  CHECK(!app->pane->list_menu);
  app->keyboard_fraction=216.0/568;
  layout_surface(app,320,568,20);
  CHECK(app->height==332);
  finger.type=SDL_FINGERDOWN;
  finger.tfinger.y=400.f/1096;
  input(app,app->window,&finger);
  CHECK(app->pane->y_down==200);
  finger.type=SDL_FINGERMOTION;
  finger.tfinger.y=360.f/1096;
  input(app,app->window,&finger);
  CHECK(app->pane->y_last==180);
  finger.type=SDL_FINGERUP;
  input(app,app->window,&finger);
  app->keyboard_fraction=0;
  SDL_SetWindowSize(app->window,390,740);
  layout(app,app->window);
  RFRequest job = { .status = "running" };
  for (int i = 0; i < 70; ++i) {
    snprintf(job.id, sizeof job.id, "request-%03d", i);
    CHECK(rf_store_request(&app->store, &job) == SQLITE_OK);
  }
  CHECK(sqlite3_exec(app->store.db,"INSERT INTO floor_live VALUES('request-069','',1,1,strftime('%s','now'))",NULL,NULL,NULL)==SQLITE_OK);
  RFSession root = { .key = "root", .m_request = "request-069", .is_root = 1, .m_agent = "agent-001" };
  RFSession child = { .key = "child", .m_request = "request-069", .modified = 2, .m_agent = "agent-002" };
  CHECK(rf_store_session(&app->store, &root) == SQLITE_OK);
  CHECK(rf_store_session(&app->store, &child) == SQLITE_OK);
  CHECK(rf_store_cursor_set(&app->store,RF_FLOOR,"11111111-1111-1111-1111-111111111111:1")==SQLITE_OK);
  sessions_rebuild(app);
  CHECK(app->pane->count == 70);
  CHECK(box_for(app,ELEM_STATUS_BASE,&frame) && frame.h==44);
  CHECK(hit(app,frame.x+10,frame.y+24)==ELEM_STATUS_BASE);
  CHECK(hit(app,30,frame.y+24)==ELEM_ROWS);
  activate_control(app,ELEM_STATUS_BASE);
  char goal_expiry[40];
  RFActionSheet goal_sheet=pane_actions(app,goal_expiry);
  CHECK(!goal_sheet.heading);
  RFActionLayout plain=action_layout(app,&goal_sheet);
  CHECK(plain.group.y==plain.body.y && plain.group.h==goal_sheet.count*ACTION_ROW);
  goal_sheet.heading="Conversation";
  RFActionLayout titled=action_layout(app,&goal_sheet);
  CHECK(titled.group.y==plain.group.y-ACTION_HEADER && titled.dismiss.y==plain.dismiss.y);
  CHECK(pane_layer(app->pane)==PRESENT_ACTIONS && box_for(app,ELEM_TOOL0+2,&frame));
  CHECK(!box_for(app,ELEM_TOOL0,&frame)); /* Request-only row has no receipt. */
  activate_control(app,ELEM_TOOL0+2);
  CHECK(pane_layer(app->pane)==PRESENT_CANCEL);
  CHECK(rf_store_cursor_set(&app->store,RF_FLOOR,"11111111-1111-1111-1111-111111111111:2")==SQLITE_OK);
  activate_control(app,ELEM_CANCEL_GOAL);
  CHECK(!pane_layer(app->pane) && !*app->pane->goal_action.selection && app->pane->count==70);
#ifdef RF_NOC_CLIENT
  CHECK(app->pane->notice && strstr(app->pane->notice,"changed"));
#endif
  activate_control(app,ELEM_VIEW);
  CHECK(pane_layer(app->pane)==PRESENT_MENU && !box_for(app,ELEM_F_READ,&frame));
  int full_height=app->height;
  for (int i=0;i<2;i++) {
    app->height=i ? 240 : full_height;
    for (int j=0;j<4;j++) {
      CHECK(box_for(app,ELEM_SORT_OPTION+j,&frame));
      CHECK(frame.y>=0 && frame.y+frame.h<=footer_top(app));
      CHECK(hit(app,frame.x+frame.w/2,frame.y+frame.h/2)==ELEM_SORT_OPTION+j);
    }
  }
  app->height=full_height;
  activate_control(app,ELEM_LIST_DISMISS);
  CHECK(box_for(app,ELEM_F_READ,&frame));
  activate_control(app,ELEM_F_READ);
  CHECK(pane_layer(app->pane)==PRESENT_READ_ALL && box_for(app,ELEM_F_CONFIRM,&frame));
  layer_key(app,SDLK_RETURN);
  CHECK(app->pane->confirm_read_all);
  activate_control(app,ELEM_F_KEEP);
  CHECK(!pane_layer(app->pane) && !box_for(app,ELEM_F_CONFIRM,&frame));
  /* Find is a native editor, not a goal composer. */
  strcpy(app->pane->draft, "keep goal");
  activate_control(app, ELEM_FIND);
  CHECK(editor_visible(app) && !compose_ready(app));
  frame = editor_frame(app);
  search = search_box(app);
  CHECK(SDL_RectEquals(&frame, &search));
  CHECK(editor_input(app, NULL, 0, 1) && app->pane->count == 70);
  CHECK(editor_input(app, "雪", strlen("雪"), 0) && !app->pane->count);
  CHECK(!strcmp(editor_value(app->pane), "雪"));
  CHECK(input(app, app->window, &echo) && !strcmp(app->pane->search, "雪"));
  key.key.keysym.sym = SDLK_BACKSPACE;
  CHECK(input(app, app->window, &key) && !strcmp(app->pane->search, "雪"));
  char too_long[RF_SMALL_SIZE];
  memset(too_long, 'x', sizeof too_long);
  CHECK(!editor_input(app, too_long, sizeof too_long, 0) && !strcmp(app->pane->search, "雪"));
  CHECK(box_for(app,ELEM_CLEAR_SEARCH,&frame));
  activate_control(app,ELEM_CLEAR_SEARCH);
  CHECK(editor_visible(app) && !app->pane->search[0] && app->pane->count==70);
  activate_control(app, ELEM_FIND);
  CHECK(!editor_visible(app) && app->pane->count == 70 && !app->pane->search[0]);
  CHECK(!strcmp(app->pane->draft, "keep goal"));
  app->pane->draft[0] = 0;
  int index = 0;
  while (index < app->pane->count && !app->pane->smodel.units[index].has_session) ++index;
  CHECK(index < app->pane->count);
  /* A different goal syncing mid-tap must not swallow this status press. */
  app->pane->pressed=ELEM_STATUS_BASE+index;
  app->pane->session_version=(RFStoreVersion){0};
  sessions_rebuild(app);
  CHECK(app->pane->pressed==ELEM_STATUS_BASE+index);
  app->pane->smodel.units[index].unread=1;
  app->pane->session_version=(RFStoreVersion){0};
  sessions_rebuild(app);
  CHECK(app->pane->pressed==ELEM_NONE);
  activate_control(app,ELEM_STATUS_BASE+index);
  goal_sheet=pane_actions(app,goal_expiry);
  CHECK(box_for(app,ELEM_TOOL0,&frame) && !strcmp(goal_sheet.items[0].title,"Mark as Unread"));
  activate_control(app,ELEM_MENU_CLOSE);
  activate_control(app, ELEM_ROWS + index);
  CHECK(!strcmp(app->pane->thread, "root"));
  // @relation(RF-SWT-HELM-012, scope=range_start, role=Test)
  CHECK(app->pane->lead_only);
  /* An expansion can commit Chat before backfill reaches the first spawn. */
  CHECK(sqlite3_exec(app->store.db,"INSERT INTO noc_transcripts VALUES('root','',30,2);"
    "WITH RECURSIVE n(i) AS (VALUES(40) UNION ALL SELECT i+1 FROM n WHERE i<99) "
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
    "SELECT 2,'root',i,i,'Assistant','Later','answer',i FROM n",NULL,NULL,NULL)==SQLITE_OK);
  app->pane->tier=2;
  app->pane->activity_line=10;
  refresh_visible_detail(app);
  CHECK(app->pane->activity_line==10 && app->pane->lv.pos==0);
  CHECK(sqlite3_exec(app->store.db,"INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms,source_part) "
    "VALUES(2,'root','first',10,'Agent spawned','Task','spawn',10,'spawn:0');"
    "UPDATE noc_transcripts SET older=0 WHERE id='root'",NULL,NULL,NULL)==SQLITE_OK);
  refresh_visible_detail(app);
  CHECK(!app->pane->activity_line && app->pane->lv.pos==0);
  CHECK(sqlite3_exec(app->store.db,"DELETE FROM entries WHERE module=2 AND thread='root';"
    "DELETE FROM noc_transcripts WHERE id='root'",NULL,NULL,NULL)==SQLITE_OK);
  CHECK(sqlite3_exec(app->store.db,"UPDATE sessions SET m_parent='root' WHERE key='child';"
    "INSERT INTO floor_lines VALUES('root',9,0,'','',1,0,'child');"
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms,agent_ref,context) VALUES"
    "(2,'root','start',1,'Agent spawned','task','spawn',1,'agent-002','Review · reader'),"
    "(2,'root','end',2,'Agent returned','answer','report',2,'agent-002','Review · reader · complete'),"
    "(2,'child','goal',1,'Submitted goal','task','goal',1,'',''),"
    "(2,'child','answer',2,'Goal report','answer','report',2,'','complete')",NULL,NULL,NULL)==SQLITE_OK);
  Pane *parent=app->pane;
  refresh_visible_detail(app);
  prepare_rows(app);
  CHECK(parent->count==2 && !strcmp(badge_text(parent->win_entries+1,0),"001"));
  CHECK(!strcmp(badge_text(parent->win_entries,0),"002"));
  for (int row=0;row<2;row++) {
    activate_control(app,ELEM_ROWS+row);
    CHECK(app->leaf==CHAT_DEPTH+1 && !strcmp(app->pane->thread,"child") && !pane_layer(app->pane));
    prepare_rows(app);
    CHECK(app->pane->count==2 && !strcmp(badge_text(app->pane->win_entries+1,0),"001"));
    activate_control(app,ELEM_BACK);
    CHECK(app->pane==parent && parent->lead_only);
  }
  RFSession grandchild={.key="grandchild",.m_request="request-069",.m_parent="child",.m_agent="agent-003"};
  CHECK(rf_store_session(&app->store,&grandchild)==SQLITE_OK);
  CHECK(sqlite3_exec(app->store.db,"INSERT INTO floor_lines VALUES('child',9,0,'','',1,0,'grandchild');"
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms,agent_ref,context) VALUES"
    "(2,'child','nested',3,'Agent returned','answer','report',3,'agent-003','Review · reader · complete')",NULL,NULL,NULL)==SQLITE_OK);
  refresh_visible_detail(app);
  prepare_rows(app);
  activate_control(app,ELEM_ROWS+1);
  Pane *middle=app->pane;
  prepare_rows(app);
  CHECK(middle->count==3 && rf_group_endpoint(&app->store,&middle->timeline,"child",1)==1);
  activate_control(app,ELEM_ROWS+2);
  CHECK(app->leaf==CHAT_DEPTH+2 && !strcmp(app->pane->thread,"grandchild") && app->pane->delegation_landing==2);
  CHECK(box_for(app,ELEM_TIER,&frame) && box_for(app,ELEM_VIEW,&frame));
  CHECK(!box_for(app,ELEM_TOOL0,&frame) && !box_for(app,ELEM_MORE,&frame));
  CHECK(rf_store_entry(&app->store,RF_FLOOR,"grandchild","answer",1,"Goal report","done")==SQLITE_OK);
  CHECK(rf_store_floor_card(&app->store,"grandchild","answer","report","complete",4,0)==SQLITE_OK);
  refresh_visible_detail(app);
  CHECK(!app->pane->delegation_landing);
  activate_control(app,ELEM_BACK);
  CHECK(app->pane==middle);
  CHECK(!box_for(app,ELEM_TOOL0+3,&frame) && timeline_box(app).w==app->width-2*RF_BAR_MARGIN);
  activate_control(app,ELEM_TOOL0+3);
  CHECK(!middle->stats_open);
  activate_control(app,ELEM_BACK);
  CHECK(app->pane==parent);
  CHECK(sqlite3_exec(app->store.db,"DELETE FROM floor_lines WHERE owner IN ('root','child');"
    "DELETE FROM entries WHERE module=2 AND (thread='grandchild' OR (thread='child' AND id='nested'));"
    "DELETE FROM sessions WHERE key='grandchild'",NULL,NULL,NULL)==SQLITE_OK);
  refresh_visible_detail(app);
  prepare_rows(app);
  activate_control(app,ELEM_ROWS);
  CHECK(app->pane==parent && !pane_layer(parent));
  CHECK(sqlite3_exec(app->store.db,"DELETE FROM entries WHERE module=2 AND thread IN ('root','child') AND id IN ('start','end','goal','answer'); UPDATE sessions SET m_parent='' WHERE key='child'",NULL,NULL,NULL)==SQLITE_OK);
  refresh_visible_detail(app);
  // @relation(RF-SWT-HELM-012, scope=range_end)
  CHECK(!box_for(app,ELEM_AGENTS,&frame) && box_for(app,ELEM_VIEW,&frame));
  CHECK(app->pane->can_cancel && app->pane->can_wrap);
  activate_control(app,ELEM_MORE);
  CHECK(!box_for(app,ELEM_F_DETAILS,&frame) && box_for(app,ELEM_TOOL0+2,&frame));
  activate_control(app,ELEM_MENU_CLOSE);
  activate_control(app,ELEM_VIEW);
  CHECK(box_for(app,ELEM_SHOW_OPTION,&frame) && !box_for(app,ELEM_F_USAGE,&frame));
  activate_control(app,ELEM_LIST_DISMISS);
  activate_control(app,ELEM_TOOL0+3);
  CHECK(app->leaf==CHAT_DEPTH+1 && app->pane!=parent && !parent->stats_open);
  CHECK(box_for(app,ELEM_BACK,&frame) && !box_for(app,ELEM_STATCLOSE,&frame));
  Pane *stats_pane=app->pane;
  app->pane->stats_ready=1;
  CHECK(box_for(app,ELEM_STATS_TAB+3,&frame) && !box_for(app,ELEM_F_RESPONSES,&frame));
  CHECK(!box_for(app,ELEM_COMBINED,&frame) && !box_for(app,ELEM_SINGLE,&frame));
  activate_control(app,ELEM_STATS_TAB+2);
  // @relation(RF-SWT-HELM-037, scope=range_start, role=Test)
  CHECK(!box_for(app,ELEM_STATS_SORT,&frame) && !box_for(app,ELEM_F_TOTALS,&frame));
  activate_control(app,ELEM_STATS_TAB+2);
  CHECK(box_for(app,ELEM_STATS_SORT+1,&frame));
  activate_control(app,ELEM_STATS_SORT+1);
  CHECK(app->pane->tool_order==1 && !box_for(app,ELEM_STATS_SORT,&frame));
  activate_control(app,ELEM_STATS_TAB+3);
  CHECK(app->pane->stats_tab==3);
  for (int sort=0;sort<6;sort++) {
    CHECK(!box_for(app,ELEM_STATS_SORT+sort,&frame));
    activate_control(app,ELEM_STATS_TAB+3);
    CHECK(box_for(app,ELEM_STATS_SORT+sort,&frame));
    activate_control(app,ELEM_STATS_SORT+sort);
    CHECK(app->pane->agent_order==sort);
  }
  activate_control(app,ELEM_STATS_TAB+1);
  CHECK(app->pane->tool_order==1);
  CHECK(!box_for(app,ELEM_F_RESPONSES,&frame) && !box_for(app,ELEM_F_TOTALS,&frame));
  activate_control(app,ELEM_F_RESPONSES);
  CHECK(!app->pane->panel.section);
  // @relation(RF-SWT-HELM-037, scope=range_end)
  // @relation(RF-SWT-HELM-038, scope=range_start, role=Test)
  char metric[48];
  CHECK(!strcmp(rf_count(5300000000LL).text,"5,300,000,000"));
  CHECK(!strcmp(rf_ratio(874,1000).text,"87.4%") && !strcmp(rf_ratio(0,0).text,"—"));
  stat_number(metric,1234567,0); CHECK(!strcmp(metric,"1,234,567"));
  stat_number(metric,123.45,1); CHECK(!strcmp(metric,"$123.45"));
  stat_number(metric,.0032,1); CHECK(!strcmp(metric,"$0.0032"));
  stat_number(metric,.00000001,1); CHECK(strcmp(metric,"$0.00"));
  stat_number(metric,0,1); CHECK(!strcmp(metric,"$0.00"));
  stat_number(metric,-1,0); CHECK(!strcmp(metric,"—"));
  duration_text(metric,sizeof metric,8072000); CHECK(!strcmp(metric,"2h 14m 32s"));
  RFAgentCount ranks[]={{.badge=1,.cost=1.001},{.badge=2,.cost=1.002},{.badge=3,.cost=-1}};
  stats_pane->stats.agent=ranks; stats_pane->stats.agents=3; stats_pane->agent_order=0;
  stats_sort(stats_pane);
  CHECK(ranks[0].badge==2 && ranks[2].badge==3);
  stats_pane->stats.agent=NULL; stats_pane->stats.agents=0;
  // @relation(RF-SWT-HELM-038, scope=range_end)
  parent->agent_count=2;
  CHECK(!stats_single_lead(parent));
  parent->agent_count=1;
  CHECK(stats_single_lead(parent) && parent->stats.agents==1 && parent->stats.agent->badge==1);
  rf_statistics_clear(&parent->stats);
  CHECK(pane_layer(app->pane)==PRESENT_STATS);
  activate_control(app,ELEM_BACK);
  CHECK(app->pane==parent);
  CHECK(rf_store_entry(&app->store, RF_FLOOR, "root", "a", 1, "User", "first") == SQLITE_OK);
  CHECK(rf_store_entry(&app->store, RF_FLOOR, "root", "b", 2, "Agent", "last") == SQLITE_OK);
  CHECK(rf_store_entry(&app->store, RF_FLOOR, "root", "c", 2, "Agent", "same line continuation") == SQLITE_OK);
  CHECK(rf_store_floor_card(&app->store,"root","a","goal","",1000,0) == SQLITE_OK);
  CHECK(rf_store_floor_card(&app->store,"root","b","answer","",3000,0) == SQLITE_OK);
  CHECK(rf_store_floor_card(&app->store,"root","c","answer","",3000,0) == SQLITE_OK);
  CHECK(rf_store_entry(&app->store,RF_FLOOR,"child","a",1,"Agent reply","child response") == SQLITE_OK);
  CHECK(rf_store_floor_card(&app->store,"child","a","answer","",2000,0) == SQLITE_OK);
  CHECK(rf_store_entry(&app->store,RF_FLOOR,"child","b",2,"Thinking","private tier") == SQLITE_OK);
  CHECK(rf_store_floor_card(&app->store,"child","b","thinking","",2500,0) == SQLITE_OK);
  // @relation(RF-SWT-HELM-012, RF-SWT-HELM-013, scope=range_start, role=Test)
  app->pane->tier = 2;
  CHECK(app->pane->lead_only);
  /* Exercise aggregate storage independently of the single-agent UI. */
  app->pane->lead_only=0;
  refresh_visible_detail(app);
  prepare_rows(app);
  CHECK(app->pane->count == 4);
  CHECK(!strcmp(app->pane->win_entries[2].origin,"child"));
  CHECK(reading_position(app,"child/a")==1);
  CHECK(app->pane->timeline.bins[0]==1 && app->pane->timeline.bins[79]==2);
  int writes=sqlite3_total_changes(app->store.db);
  refresh_visible_detail(app);
  CHECK(sqlite3_total_changes(app->store.db)==writes);
  CHECK(rf_group_seek(&app->pane->timeline,1500)==1 && rf_group_seek(&app->pane->timeline,3000)==2);
  advance_effects(app,SDL_GetTicks()+500);
  CHECK(box_for(app,ELEM_TIMELINE,&frame));
  for (int mouse=0;mouse<=1;mouse++) {
    Pane *p=app->pane;
    int tx=pane_x(app,app->leaf)+frame.x+10,ty=frame.y+20;
    p->y_down=0; /* A previous list press must not set the chart's drag axis. */
    route_pointer(app,0,tx,ty,mouse);
    CHECK(app->captured==p && p->scrubbing);
    route_pointer(app,2,tx,ty,mouse);
    CHECK(!app->captured && !p->scrubbing && !p->seek_pending);
    route_pointer(app,0,tx,ty,mouse);
    route_pointer(app,1,tx+60,ty+2,mouse);
    CHECK(p->seek_pending && p->seek_x==frame.x+70 && !app->gesture);
    route_pointer(app,2,-10,ty+80,mouse);
    CHECK(!app->captured && !p->scrubbing && !p->seek_pending);
    route_pointer(app,0,tx,ty,mouse);
    if (mouse) {
      app->sync_open=1;
      route_pointer(app,2,tx,ty,mouse);
      app->sync_open=0;
    } else cancel_pointer(app);
    CHECK(!app->captured && !p->scrubbing && !p->seek_pending);
    route_pointer(app,1,tx+30,ty,mouse);
    CHECK(!p->scrubbing && !p->seek_pending);
  }
  char displayed[RF_TITLE_SIZE];
  floor_task_title(displayed,"review main and iOS for refAInery on HELM");
  CHECK(!strcmp(displayed,"Review main and iOS for refAInery on HELM"));
  RFEntry sender={.actor="agent",.author="Operator steering",.card="steering"};
  CHECK(!floor_mine(&sender));
  strcpy(sender.actor,"harness");
  CHECK(floor_mine(&sender));
  for (int theme=0;theme<2;theme++) {
    const RFTheme *saved_theme=app->theme;
    app->theme=theme ? &rf_cleanroom : &rf_after_hours;
    int saved=app->width;
    const int sizes[]={320,360,375,440};
    for (int j=0;j<4;j++) {
      app->width=sizes[j];
      CHECK(box_for(app,ELEM_TIMELINE,&frame) && frame.w>160);
      CHECK(detail_top(app)==NAV_BAR_H+48 && !box_for(app,ELEM_TIER1,&frame));
      CHECK(box_for(app,ELEM_TOOL0+3,&frame) && frame.x+frame.w<=app->width);
      CHECK(box_for(app,ELEM_TIER,&frame) && frame.h==44 && frame.y==app->height-48);
      CHECK(box_for(app,ELEM_MORE,&frame) && frame.x+frame.w==app->width-RF_BAR_MARGIN);
    }
    app->width=saved; app->theme=saved_theme;
  }
  app->pane->tier = 3;
  refresh_visible_detail(app);
  prepare_rows(app);
  CHECK(app->pane->count == 4);
  // @relation(RF-SWT-HELM-012, RF-SWT-HELM-013, scope=range_end)
  activate_control(app,ELEM_ROWS+1);
  CHECK(app->pane->reader.text && !strcmp(app->pane->reader.text,"child response"));
  activate_control(app,ELEM_CLOSE_TEXT);
  app->pane->tier = 4;
  refresh_visible_detail(app);
  CHECK(app->pane->count == 5);
  prepare_rows(app);
  int hidden=floor_doc_slot(app->pane,"child/b");
  CHECK(hidden>=0 && !strstr(app->pane->win_entries[hidden].text,"private tier"));
  activate_control(app,ELEM_ROWS+2);
  CHECK(!app->pane->reader.text);
  app->pane->tier = 2;
  refresh_visible_detail(app);
  prepare_rows(app);
  activate_control(app, ELEM_ORDER);
  prepare_rows(app);
  activate_control(app, ELEM_ROWS);
  CHECK(app->pane->reader.text && !strcmp(app->pane->reader.text, "last"));
  activate_control(app, ELEM_CLOSE_TEXT);
  activate_control(app, ELEM_ORDER);
  prepare_rows(app);
  activate_control(app, ELEM_ROWS);
  CHECK(app->pane->reader.text && !strcmp(app->pane->reader.text, "first"));
  activate_control(app, ELEM_CLOSE_TEXT);
  // @relation(RF-SW-TEST-HELM-DOC-001, RF-SW-TEST-HELM-DOC-007, scope=range_start, role=Test)
  CHECK(!sqlite3_exec(app->store.db,
    "INSERT INTO noc_transcripts VALUES('root','',0,2);"
    "INSERT INTO documents VALUES"
    "(2,'root','a','',0,'rf-md-1','desc:2',1,'',0,NULL,'[]','',''),"
    "(2,'root','a','',1,'rf-md-1','desc:2',1,'',0,'**Answer**','[]','',''),"
    "(2,'root','a','',2,'rf-md-1','desc:2',1,'',0,'```\n**literal**\n```','[]','','')",
    NULL,NULL,NULL));
  refresh_visible_detail(app);
  prepare_rows(app);
  activate_control(app,ELEM_ROWS);
  RFMarkdown *card=&app->pane->reader.doc;
  CHECK(card->nblocks==3 && !strcmp(rf_md_copy(card,1),"Answer"));
  CHECK(card->blocks[2].code && !strcmp(rf_md_copy(card,2),"**literal**"));
  reader_scroll(&app->pane->reader,app->width,app->height,0);
  int card_runs=card->count;
  unsigned card_serial=card->serial;
  CHECK(card_runs>0);
  refresh_visible_detail(app);
  CHECK(app->pane->reader.text && card->nblocks==3 && card->count==card_runs && card->serial!=card_serial);
  CHECK(!sqlite3_exec(app->store.db,
    "UPDATE documents SET markdown='[Answer](https://example.invalid/updated)' "
    "WHERE module=2 AND owner='root' AND id='a' AND slot=1",NULL,NULL,NULL));
  refresh_visible_detail(app);
  CHECK(app->pane->reader.text && !card->count && !strcmp(rf_md_copy(card,1),"Answer"));
  reader_scroll(&app->pane->reader,app->width,app->height,0);
  RFMarkdownRun *updated=card->runs+rf_md_first(card,card->blocks[1].row);
  CHECK(updated->url && !strcmp(updated->url,"https://example.invalid/updated"));
  activate_control(app,ELEM_CLOSE_TEXT);
  // @relation(RF-SW-TEST-HELM-DOC-001, RF-SW-TEST-HELM-DOC-007, scope=range_end)
  job.cancel = 1;
  CHECK(rf_store_request(&app->store, &job) == SQLITE_OK);
  refresh_visible_detail(app);
  CHECK(!app->pane->can_cancel && !app->pane->can_wrap);
  for (int i=LIST;i<=LAST_DEPTH;i++) chat_clear(&app->panes[i]);
  rf_session_clear(&app->panes[WORKSPACE_DEPTH].smodel);
  rf_store_close(&app->store);
  rf_factory_clear(&app->factory);
  SDL_DestroyRenderer(app->renderer);
  SDL_DestroyWindow(app->window);
  free(app);
  SDL_Quit();
  return 0;
}
