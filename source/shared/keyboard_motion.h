/* The drawable, viewport and input coordinates never resize for a keyboard.
 * Only change usable height, preserving an unpinned reader's scroll position.
 * Running layout_surface every frame would cancel pointers and navigation. */
static void keyboard_tick(App *app,Uint32 now,double native_phase)
{
  RFKeyboardMotion *k=&app->keyboard;
  Pane *p=k->owner;
  if (!p) return;
  Uint32 elapsed=now-k->started;
  double t=1.;
  /* UIKit may start on a later transaction. Follow a live sample past
   * the notification deadline, but bound the lifetime of a stalled clock. */
  int sampled=native_phase>=0 && native_phase<1;
  if ((elapsed<k->duration || (sampled && elapsed<2*k->duration)) &&
      !app->background && p==&app->panes[app->leaf] && !app->slide) {
    if (sampled) {
      /* The presentation layer reports the previous scanout. Estimate the
       * next one from two samples; never project more than one frame ahead. */
      t=native_phase;
      if (k->last_elapsed && elapsed>k->last_elapsed) {
        double frames=(elapsed-k->last_elapsed)*RF_MOTION_HZ/1000.;
        t+=fmin((1.-t)*.75,(native_phase-k->last_sample)/fmax(1.,frames));
      }
      k->last_sample=native_phase;
      k->last_elapsed=elapsed;
    } else {
      /* UIKit can notify before Core Animation commits its first frame. */
      t=rf_ease_in_out((double)elapsed/k->duration);
    }
    t=fmax(t,k->phase);
  }
  k->phase=t;
  Pane *saved=app->pane;
  app->pane=p;
  RowCtx context={.app=app};
  RFListModel model=make_model(&context);
  int pinned=!p->newest && !p->lv.fling && !p->down &&
    p->lv.pos>=rf_list_max(&p->lv,&model,area_height(app))-2;
  double compact=35./app->viewport_h;
  double from=fmax(compact,k->from_editor),to=fmax(compact,k->to_editor);
  app->keyboard_fraction=t==1 ? k->to : k->from+(k->to-k->from)*t;
  app->editor_fraction=t==1 ? k->to_editor : from+(to-from)*t;
  app->height=app->viewport_h-app->viewport_top-(int)round(app->viewport_h*app->keyboard_fraction);
  if (t==1) k->owner=NULL;
  if (!p->down && !p->lv.fling) {
    double end=rf_list_max(&p->lv,&model,area_height(app));
    p->lv.pos=pinned ? end : fmin(end,p->lv.pos);
  }
  app->pane=saved;
  app->dirty=1;
}

#if defined(__IPHONEOS__) || defined(RF_TEST_PLATFORM_EDITOR)
/* Start from the last displayed geometry, including interrupted transitions.
 * Duplicate WillChangeFrame/WillShow notifications must not reset the clock. */
static int keyboard_target(App *app,double covered,double editor,Uint32 now,Uint32 duration)
{
  RFKeyboardMotion *k=&app->keyboard;
  Pane *p=app->text_pane;
  if (!(covered>=0 && covered<1 && editor>=0 && editor<1)) return 0;
  if (!covered) editor=0;
  if (k->owner ? k->to==covered && k->to_editor==editor :
      app->keyboard_fraction==covered && app->editor_fraction==editor) return 0;
  app->dirty=1;
  if (!p || p->screen!=DETAIL || p->workspace!=CHAT_LIST || app->multi || !app->viewport_h) {
    /* Search, mail and goal forms retain their ordinary layout wake. */
    k->owner=NULL;
    app->keyboard_fraction=covered;
    app->editor_fraction=editor;
    return 0;
  }
  *k=(RFKeyboardMotion){.owner=p,.started=now,.duration=app->animate_feedback ? duration : 0,
    .from=app->keyboard_fraction,.to=covered,.from_editor=app->editor_fraction,.to_editor=editor};
  if (!k->duration) keyboard_tick(app,now,1.);
  return k->owner!=NULL;
}
#endif
