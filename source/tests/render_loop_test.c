/* Exercise the app's update and render steps with SDL's dummy software renderer. */
#define SDL_MAIN_HANDLED
#include <SDL.h>

static unsigned presents, draws_at_last_present;
static void count_present(SDL_Renderer *renderer);
#define SDL_RenderPresent count_present
#define main helm_main
#include "../shared/main.c"
#undef main
#undef SDL_RenderPresent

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

int main(void)
{
  CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) == 0);
  App *app = calloc(1, sizeof *app);
  CHECK(app);
  active_app = app;
  app->window = SDL_CreateWindow("test", 0, 0, WIDTH, HEIGHT, SDL_WINDOW_HIDDEN);
  CHECK(app->window);
  app->renderer = SDL_CreateRenderer(app->window, -1, SDL_RENDERER_SOFTWARE);
  CHECK(app->renderer);
  app->theme = &rf_foundry;
  app->animate_feedback = 1; /* Normal foreground UI. */
  app->enter_t = ENTER_MAX;
  layout(app, app->window);

  CHECK(advance(app, 0) == 1);
  CHECK(app->frame == 0 && presents == 0); /* Updating must not draw. */
  CHECK(render_frame(app, NULL) == 0);
  CHECK(draws_at_last_present == 1 && presents == 1);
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

  SDL_Event lifecycle = { .type = SDL_APP_WILLENTERBACKGROUND };
  CHECK(SDL_PushEvent(&lifecycle) == 1 && SDL_PushEvent(&exposed) == 1);
  CHECK(advance(app, 0) == 0 && app->dirty);
  lifecycle.type = SDL_APP_DIDENTERFOREGROUND;
  CHECK(SDL_PushEvent(&lifecycle) == 1);
  CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  CHECK(advance(app, 0) == 0 && app->frame == presents);

  /* Effects and destructive confirmation expire even without rendering;
   * include a tick wraparound in the synthetic timeline. */
  Uint32 start = (Uint32)-80;
  app->pop_id = ELEM_BACK;
  app->pop_started = app->fade_started = app->enter_started = start;
  app->enter_t = 0;
  app->entering = 1;
  app->slide = SLIDE_FRAMES;
  app->fade = FADE_FRAMES;
  app->cancel_until = start + CANCEL_CONFIRM_MS;
  app->cancel_armed = 1;
  advance_effects(app, start + 100);
  CHECK(app->slide == 4 && app->pop_age == 6 && app->fade == 1);
  advance_effects(app, start + 550);
  CHECK(!animating(app) && app->enter_t == ENTER_MAX && !app->slide && app->cancel_armed);
  app->dirty = 0;
  advance_effects(app, start + CANCEL_CONFIRM_MS);
  CHECK(!app->cancel_armed && app->dirty && app->frame == presents);

  SDL_SetWindowSize(app->window, 820, 440);
  layout(app, app->window);
  int logical_w = 0, logical_h = 0;
  SDL_RenderGetLogicalSize(app->renderer, &logical_w, &logical_h);
  CHECK(logical_w == 820 && logical_h == 440);
  SDL_Rect floor = card_box(app, 1);
  CHECK(floor.y + floor.h < finish_box(app).y);
  CHECK(hit(app, floor.x + floor.w - 1, floor.y + 1) == ELEM_FLOOR);

  CHECK(rf_store_open(&app->store, ":memory:") == SQLITE_OK);
  CHECK(sqlite3_exec(app->store.db, "CREATE TRIGGER reject_send BEFORE INSERT ON outbox "
                     "BEGIN SELECT raise(ABORT,'fixture failure'); END", NULL, NULL, NULL) == SQLITE_OK);
  app->screen = DETAIL;
  app->module = RF_MESS;
  app->writing = 1;
  strcpy(app->thread, "fixture");
  char text[TEXT_LIMIT + 1];
  memset(text, '"', TEXT_LIMIT - 3);
  memcpy(text + TEXT_LIMIT - 3, "雪", sizeof "雪");
  strcpy(app->draft, text);
  SDL_SetWindowSize(app->window, 390, 1100);
  layout(app, app->window);
  SDL_RenderGetLogicalSize(app->renderer, &logical_w, &logical_h);
  CHECK(logical_w == 390 && logical_h == 1100);
  CHECK(app->writing && !strcmp(app->draft, text));
  SDL_Rect queue = queue_box(app);
  CHECK(queue.x + queue.w == logical_w - 13);
  click(app, queue.x + 1, queue.y + 1);
  CHECK(app->writing && !strcmp(app->draft, text) && app->pending_n == 0);
  CHECK(sqlite3_exec(app->store.db, "DROP TRIGGER reject_send", NULL, NULL, NULL) == SQLITE_OK);
  click(app, queue.x + 1, queue.y + 1);
  CHECK(!app->writing && !app->draft[0] && app->pending_n == 1);
  CHECK(!strcmp(app->win_pending[0].text, text));
  rf_store_close(&app->store);
  SDL_DestroyRenderer(app->renderer);
  SDL_DestroyWindow(app->window);
  free(app);
  SDL_Quit();
  return 0;
}
