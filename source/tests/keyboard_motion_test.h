/* Replay UIKit notifications on the shared renderer's clock. */
static void check_keyboard_motion(void)
{
  App *a=calloc(1,sizeof *a);
  CHECK(a && !rf_store_open(&a->store,":memory:"));
  a->window=SDL_CreateWindow("Keyboard",0,0,320,568,SDL_WINDOW_HIDDEN);
  a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
  CHECK(a->window && a->renderer);
  a->theme=&rf_after_hours;
  a->animate_feedback=1;
  a->leaf=CHAT_DEPTH;
  Pane *p=a->pane=&a->panes[a->leaf];
  p->module=RF_MESS; p->screen=DETAIL; p->workspace=CHAT_LIST;
  strcpy(p->thread,"fixture");
  layout_surface(a,320,568,20);
  for (int i=1;i<=20;i++) {
    char id[16]; snprintf(id,sizeof id,"event%d",i);
    CHECK(!rf_store_entry(&a->store,RF_MESS,p->thread,id,i,"Ada","Hello"));
  }
  refresh_visible_detail(a); prepare_rows(a);
  SDL_Rect initial=composer_box(a),button=queue_box(a);
  int bottom=initial.y+initial.h;
  CHECK(p->lv.pos>0 && bottom==button.y+button.h);
  activate_control(a,ELEM_COMPOSER);
  CHECK(editor_input(a,"Hello",5,0));
  CHECK(keyboard_target(a,216./568,75./568,1000,400));
  CHECK(animating(a) && a->height==548);
  /* Use a nonlinear native sample rather than half of the elapsed time. */
  keyboard_tick(a,1200,.75);
  SDL_Rect field=editor_frame(a),send=queue_box(a);
  CHECK(a->height==386 && field.h==65 && field.y+field.h==bottom-162);
  CHECK(send.y+send.h==field.y+field.h && hit(a,send.x+5,send.y+5)==ELEM_QUEUE);
  CHECK(rf_list_y(&p->lv,p->count,CHAT_ESTIMATE)-(int)p->lv.pos==area_height(a));
  CHECK(!keyboard_target(a,216./568,75./568,1200,400)); /* WillShow + WillChangeFrame */
  advance_effects(a,1400);
  CHECK(a->height==332 && editor_frame(a).h==75 && !animating(a));
  SDL_Rect raised=composer_box(a);
  CHECK(keyboard_target(a,0,0,1500,400));
  activate_control(a,ELEM_QUEUE); /* Simulate notification during resign. */
  CHECK(p->pending_n==1 && !p->writing && !a->text_pane && !p->draft[0]);
  CHECK(composer_box(a).y==raised.y && composer_box(a).h==raised.h);
  a->motion_sampled=1500;
  prepare_rows(a);
  CHECK(p->motion.entering && p->motion.shift>0);
  int push=p->motion.shift;
  advance_effects(a,1700);
  field=composer_box(a); send=queue_box(a);
  CHECK(a->height==440 && field.h==55 && field.y+field.h==bottom-108);
  CHECK(send.y+send.h==field.y+field.h && abs(2*p->motion.shift-push)<=1);
  prepare_rows(a); draw(a);
  advance_effects(a,1900);
  CHECK(!animating(a) && a->height==548 && composer_box(a).y==initial.y && !p->motion.shift);
  CHECK(rf_list_y(&p->lv,p->count+1,CHAT_ESTIMATE)-(int)p->lv.pos==area_height(a));

  /* Reversal and dismissal without sending retain a history reader's anchor. */
  p->lv.pos=42;
  activate_control(a,ELEM_COMPOSER);
  CHECK(keyboard_target(a,216./568,75./568,2000,300));
  keyboard_tick(a,2100,.5);
  int halfway=composer_box(a).y;
  CHECK(keyboard_target(a,0,0,2100,200));
  stop_text(a);
  CHECK(composer_box(a).y==halfway);
  advance_effects(a,2300);
  CHECK(!animating(a) && p->lv.pos==42 && p->pending_n==1 && a->height==548);

  /* The SDL frame will be presented after, not at, the native sample.
   * Lead by at most one frame, without extrapolating a long stall. */
  p->module=RF_FLOOR; p->session_detail=1;
  activate_control(a,ELEM_COMPOSER);
  CHECK(keyboard_target(a,216./568,75./568,2400,250));
  keyboard_tick(a,2480,.25);
  keyboard_tick(a,2497,.35);
  CHECK(a->height>=450 && a->height<=453);
  keyboard_tick(a,2610,.90);
  CHECK(a->height>332 && a->height<354);
  /* Core Animation can commit after the notification. Don't snap the
   * remaining distance at the nominal deadline while UIKit is moving. */
  keyboard_tick(a,2650,.95);
  CHECK(animating(a) && a->height>332 && a->height<344);
  advance_effects(a,2680);
  CHECK(!animating(a) && a->height==332 && p->lv.pos==42);
  /* Keyboard switches may resize the editor without a hide/show pair. */
  CHECK(keyboard_target(a,260./568,75./568,2700,200));
  keyboard_tick(a,2800,.5);
  CHECK(a->height==310 && editor_frame(a).h==75);
  CHECK(!keyboard_target(a,0,0,2810,0));
  stop_text(a);
  CHECK(a->height==548 && p->lv.pos==42 && !animating(a));
  chat_clear(p);
  rf_store_close(&a->store);
  rf_ui_purge(&a->ui);
  SDL_DestroyRenderer(a->renderer);
  SDL_DestroyWindow(a->window);
  free(a);
}
