#ifndef RF_STARTUP_CACHE_H
#define RF_STARTUP_CACHE_H

/* Connected startup only. No module bindings, loader, media, NOC worker
 * or dispatch may run until the mandatory cache migrations have succeeded. */
static void cache_boot_upgrade(App *app)
{
  int rc=rf_noc_outbox_upgrade(&app->store);
  app->cache_rc=rc;
  if (rc!=SQLITE_OK) {
    boot("boot: cache upgrade failed (%d: %s)\n",rc,sqlite3_errstr(rc));
    app->cache_boot=CACHE_BLOCKED;
    app->dirty=1;
    return;
  }
  app->cache_boot=CACHE_READY;
  const char *path=sqlite3_db_filename(app->store.db,"main");
  if (path && *path) app->loader=loader_open(path);
  if (!rf_noc_worker_start(app->noc)) {
    app->pane->notice="NOC worker unavailable";
    boot("boot: worker-unavailable\n");
  } else {
    boot("boot: worker-started\n");
#ifdef RF_IOS_BACKGROUND
    rf_ios_background_start();
#endif
  }
#ifdef RF_HELM_MEDIA
  media_start(app);
#endif
  first_home(app);
}

static void cache_boot_begin(App *app)
{
  if (rf_rec_list_indexed(&app->store)) cache_boot_upgrade(app);
  else {
    app->cache_boot=CACHE_PRESENT;
    app->dirty=1;
  }
}

static int cache_panel_top(const App *app)
{
  return (app->height-248)/2;
}

static SDL_Rect cache_retry_box(const App *app)
{
  return (SDL_Rect){(app->viewport_w-160)/2,cache_panel_top(app)+176,160,44};
}

static void cache_retry_control(App *app,RFControls *pass)
{
  rf_button(pass,1,cache_retry_box(app),"Retry update");
}

static void cache_boot_draw(App *app)
{
  SDL_Color bg=app->theme->soot;
  SDL_SetRenderDrawColor(app->renderer,bg.r,bg.g,bg.b,bg.a);
  SDL_RenderClear(app->renderer);
  ++app->frame;
#ifdef RF_SYSTEM_TEST
  rf_observe_begin(app->frame,app->viewport_w,app->viewport_h,app->leaf,0);
  rf_observe_overlay();
#endif
  rf_ui_begin(&app->ui,app->renderer,app->theme,app->frame,8);
  int width=app->viewport_w<400 ? app->viewport_w : 400;
  int left=(app->viewport_w-width)/2+24, top=cache_panel_top(app);
  width-=48;
  rf_label(&app->ui,"HELM",left,top,width,1,RF_FOOTER);
  rf_wordmark(&app->ui,left,top+18);
  if (app->cache_boot==CACHE_BLOCKED) {
    const char *advice;
    switch (app->cache_rc) {
      case SQLITE_FULL: advice="Free storage, then retry. Do not clear HELM data."; break;
      case SQLITE_NOMEM: advice="Close other apps or tabs, then retry."; break;
      case SQLITE_BUSY: case SQLITE_LOCKED: advice="Close other HELM windows, then retry."; break;
      default: advice="Retry or contact support. Do not clear HELM data."; break;
    }
    rf_label(&app->ui,"Could not update saved data",left,top+69,width,2,RF_HEADLINE);
    rf_label(&app->ui,advice,left,top+120,width,2,RF_BODY);
    RFControls paint={.paint=&app->ui};
    cache_retry_control(app,&paint);
  } else {
    rf_label(&app->ui,"Updating saved data",left,top+69,width,2,RF_HEADLINE);
    rf_label(&app->ui,"Keep refAInery open.",left,top+120,width,2,RF_BODY);
  }
  SDL_RenderPresent(app->renderer);
#ifdef RF_SYSTEM_TEST
  rf_observe_present(0);
#endif
  app->dirty=0;
  if (app->cache_boot==CACHE_PRESENT) {
    /* Give the compositor (including the browser's RAF loop) a chance
     * to show this frame before starting the synchronous transaction. */
    app->cache_boot=CACHE_WAIT;
    app->cache_due=SDL_GetTicks()+32;
  }
}

/* Consume all normal input while held at startup. Let the app's existing
 * window and lifecycle handlers continue to service pause/quit/resize. */
static int cache_boot_input(App *app,const SDL_Event *event)
{
  RFControls hit={.x=-1,.y=-1};
  Uint32 pointer=0;
  int press=0, enter=0;
  switch (event->type) {
    case SDL_QUIT: case SDL_APP_TERMINATING: case SDL_APP_LOWMEMORY: case SDL_APP_DIDENTERFOREGROUND:
      return 0;
    case SDL_APP_WILLENTERBACKGROUND:
      app->cache_pressed=0;
      return 0;
    case SDL_WINDOWEVENT:
      if (event->window.event==SDL_WINDOWEVENT_FOCUS_LOST) app->cache_pressed=0;
      return 0;
    case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP:
      if (event->button.which==SDL_TOUCH_MOUSEID || event->button.button!=SDL_BUTTON_LEFT) return 1;
      hit.x=event->button.x;
      hit.y=event->button.y;
      pointer=SDL_MOUSEBUTTONDOWN;
      press=event->type==pointer;
      break;
    case SDL_FINGERDOWN: case SDL_FINGERUP:
      hit.x=(int)(event->tfinger.x*app->viewport_w);
      hit.y=(int)(event->tfinger.y*app->viewport_h)-app->viewport_top;
      pointer=SDL_FINGERDOWN;
      press=event->type==pointer;
      break;
    case SDL_KEYDOWN:
      enter=!event->key.repeat && (event->key.keysym.sym==SDLK_RETURN || event->key.keysym.sym==SDLK_KP_ENTER);
      break;
    default: return 1;
  }
  if (app->cache_boot==CACHE_BLOCKED && !app->background) {
    cache_retry_control(app,&hit);
    /* A different finger (or a mouse release) cannot complete the tap. */
    int released=pointer && !press && app->cache_pressed==pointer &&
      (pointer!=SDL_FINGERDOWN || (event->tfinger.touchId==app->cache_touch &&
                                   event->tfinger.fingerId==app->cache_finger));
    if (press && hit.result && !app->cache_pressed) {
      app->cache_pressed=pointer;
      if (pointer==SDL_FINGERDOWN) {
        app->cache_touch=event->tfinger.touchId;
        app->cache_finger=event->tfinger.fingerId;
      }
    }
    if (enter || (released && hit.result)) {
      app->cache_boot=CACHE_PRESENT;
      app->dirty=1;
    }
    if (released || enter) app->cache_pressed=0;
  }
  return 1;
}
#endif
