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
  app->pane = &app->panes[HOME];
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

  SDL_Event lifecycle = { .type = SDL_APP_WILLENTERBACKGROUND };
  CHECK(SDL_PushEvent(&lifecycle) == 1 && SDL_PushEvent(&exposed) == 1);
  CHECK(advance(app, 0) == 0 && app->dirty);
  lifecycle.type = SDL_APP_DIDENTERFOREGROUND;
  CHECK(SDL_PushEvent(&lifecycle) == 1);
  CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  /* Re-bake purged labels over bounded frames, then return to idle. */
  for (int i = 0; app->dirty && i < 8; ++i)
    CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  CHECK(app->ui.ink_bytes && app->ui.ink_bytes <= RF_TEXT_BYTES);
  CHECK(advance(app, 0) == 0 && app->frame == presents);

  /* Effects and destructive confirmation expire even without rendering;
   * include a tick wraparound in the synthetic timeline. */
  Uint32 start = (Uint32)-80;
  app->pane->pop_id = ELEM_BACK;
  app->pane->pop_started = app->fade_started = app->enter_started = start;
  app->enter_t = 0;
  app->entering = 1;
  app->slide = SLIDE_FRAMES;
  app->fade = FADE_FRAMES;
  app->pane->cancel_until = start + CANCEL_CONFIRM_MS;
  app->pane->cancel_armed = 1;
  advance_effects(app, start + 100);
  CHECK(app->slide == 4 && app->pane->pop_age == 6 && app->fade == 1);
  advance_effects(app, start + 550);
  CHECK(!animating(app) && app->enter_t == ENTER_MAX && !app->slide && app->pane->cancel_armed);
  app->dirty = 0;
  advance_effects(app, start + CANCEL_CONFIRM_MS);
  CHECK(!app->pane->cancel_armed && app->dirty && app->frame == presents);

  SDL_SetWindowSize(app->window, 820, 440);
  layout(app, app->window);
  int logical_w = 0, logical_h = 0;
  SDL_RenderGetLogicalSize(app->renderer, &logical_w, &logical_h);
  CHECK(logical_w == 820 && logical_h == 440);
  SDL_Rect floor = card_box(app, 1);
  CHECK(floor.y + floor.h < finish_box(app).y);
  CHECK(hit(app, floor.x + floor.w - 1, floor.y + 1) == ELEM_FLOOR);

  /* Geometry and input must agree even before the next draw. */
  app->pane = &app->panes[LIST];
  app->pane->screen = LIST;
  app->pane->module = RF_FLOOR;
  app->networked = app->fixture_write = 1;
  int goal = hit(app, 17, app->height - FOOT + 25);
  CHECK(goal == ELEM_GOAL);
  SDL_Rect frame;
  CHECK(box_for(app, goal, &frame) && frame.x == 17);
  CHECK(hit(app, frame.x + frame.w, frame.y) == ELEM_NONE);
  app->pane->search_on = 1;
  SDL_Rect search = search_box(app);
  int field = hit(app, search.x, search.y);
  CHECK(field == ELEM_SEARCH && field != ELEM_FIND);
  CHECK(box_for(app, field, &frame) && SDL_RectEquals(&frame, &search));
  SDL_Rect toggle = chip_box(app, 3);
  pointer(app, 0, search.x, search.y, 1);
  pointer(app, 2, toggle.x, toggle.y, 1);
  CHECK(app->pane->search_on && app->pane->pop_id == ELEM_NONE);
  app->pane->search_on = 0;
  app->fixture_write = 0;
  app->pane = &app->panes[DETAIL];
  app->pane->screen = DETAIL;
  app->pane->module = RF_MESS;
  SDL_Rect editor = composer_box(app), send = queue_box(app);
  CHECK(hit(app, editor.x, editor.y) == ELEM_NONE);
  CHECK(hit(app, send.x, send.y) == ELEM_NONE);
  app->networked = 0;
  CHECK(hit(app, editor.x, editor.y) == ELEM_COMPOSER);
  CHECK(hit(app, send.x, send.y) == ELEM_NONE);
  strcpy(app->pane->draft, "test");
  CHECK(hit(app, send.x, send.y) == ELEM_QUEUE);
  app->pane->stats_open = 1;
  CHECK(hit(app, send.x, send.y) == ELEM_NONE);
  CHECK(!box_for(app, ELEM_QUEUE, &frame));
  SDL_Rect close = stats_close_box(app);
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
  CHECK(queue.x + queue.w == logical_w - 13);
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
  CHECK(seed(&app->store) == SQLITE_OK);
  app->leaf = HOME;
  app->pane = &app->panes[HOME];
  SDL_SetWindowSize(app->window, 800, 440);
  layout(app, app->window);
  CHECK(app->multi && app->width == 400 && app->leaf == HOME);
  SDL_Rect mess = card_box(app, 0);
  route_pointer(app, 0, mess.x + 4, mess.y + 4, 1);
  route_pointer(app, 2, mess.x + 4, mess.y + 4, 1);
  CHECK(app->leaf == LIST && app->offset == 0);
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
  CHECK(app->leaf == DETAIL && app->offset == 400 && app->pane->thread[0]);
  CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  int list_y = HEAD + 15;
  wheel_at(app, 40, 0, -2);
  CHECK(app->panes[LIST].lv.pos > 0);
  double list_pos = app->panes[LIST].lv.pos;
  route_pointer(app, 0, 185, list_y, 1);
  route_pointer(app, 1, 355, list_y, 1);
  route_pointer(app, 2, 355, list_y, 1);
  CHECK(app->offset == 230 && app->panes[LIST].lv.pos == list_pos && app->leaf == DETAIL);
  char first_thread[RF_ID_SIZE];
  strcpy(first_thread, app->pane->thread);
  strcpy(app->pane->draft, "save on sibling navigation");
  int x = app->width - app->offset + 40;
  route_pointer(app, 0, x, list_y + 60, 1);
  route_pointer(app, 2, x, list_y + 60, 1);
  CHECK(app->leaf == DETAIL && strcmp(first_thread, app->pane->thread));
  char saved[RF_TEXT_SIZE];
  CHECK(rf_store_draft_get(&app->store, RF_MESS, first_thread, saved, sizeof saved) == SQLITE_OK);
  CHECK(!strcmp(saved, "save on sibling navigation") && !app->pane->draft[0]);
  CHECK(app->offset == 400 && app->panes[LIST].lv.pos == list_pos);
  SDL_Event key = { .key = { .type = SDL_KEYDOWN, .keysym = { .sym = SDLK_LEFT } } };
  CHECK(input(app, app->window, &key) && app->offset == 0 && app->leaf == DETAIL);
  key.key.keysym.sym = SDLK_RIGHT;
  CHECK(input(app, app->window, &key) && app->offset == 400 && app->leaf == DETAIL);
  SDL_Rect compose = composer_box(app);
  x = pane_x(app, DETAIL) + compose.x + 5;
  route_pointer(app, 0, x, compose.y + 5, 1);
  route_pointer(app, 2, x, compose.y + 5, 1);
  SDL_Event text_input = { .text = { .type = SDL_TEXTINPUT, .text = "keep this on resize" } };
  CHECK(input(app, app->window, &text_input) && app->text_pane == app->pane);
  SDL_SetWindowSize(app->window, 1370, 740);
  layout(app, app->window);
  CHECK(app->multi && app->offset == 0 && pane_at(app, 2 * app->width + 20) == app->pane);
  CHECK(advance(app, 0) == 1 && render_frame(app, NULL) == 0);
  SDL_SetWindowSize(app->window, 719, 740);
  layout(app, app->window);
  CHECK(!app->multi && app->width == 719 && app->leaf == DETAIL);
  CHECK(app->text_pane == app->pane && !strcmp(app->pane->draft, "keep this on resize"));
  SDL_SetWindowSize(app->window, 390, 740);
  layout(app, app->window);
  CHECK(!app->multi && app->leaf == DETAIL && !strcmp(app->pane->draft, "keep this on resize"));
  route_pointer(app, 0, 30, 27, 1);
  route_pointer(app, 2, 30, 27, 1);
  CHECK(app->leaf == LIST && app->pane->lv.pos == list_pos);
  rf_store_close(&app->store);
  SDL_DestroyRenderer(app->renderer);
  SDL_DestroyWindow(app->window);
  free(app);
  SDL_Quit();
  return 0;
}
