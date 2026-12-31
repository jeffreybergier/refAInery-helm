/* The drawable, viewport and input coordinates never resize for a keyboard.
 * Only change usable height, preserving an unpinned reader's scroll position.
 * Running layout_surface every frame would cancel pointers and navigation. */
static void chat_resize(App *app,int old_area)
{
  Pane *p=app->pane;
  int area=area_height(app);
  if (area==old_area || p->down || p->lv.fling) return;
  RowCtx context={.app=app};
  RFListModel model=make_model(&context);
  int pinned=!p->newest && p->lv.pos>=rf_list_max(&p->lv,&model,old_area)-2;
  double end=rf_list_max(&p->lv,&model,area);
  p->lv.pos=pinned ? end : fmin(end,p->lv.pos);
}

static void composer_tick(App *app,Uint32 now)
{
  Pane *p=app->pane;
  int active=p->writing && !p->artwork[0];
  if (app->keyboard.owner==p && !app->keyboard.to && !active) return;
  int width=active && mess_grow(app) ? compact_field_width(app) : 0;
  if (p->composer.measured_width!=width) {
    /* Measure only after edits or width changes, never at the animated
     * width: a draft that fits when expanded would otherwise oscillate. */
    p->composer.measured_width=width;
    int expand=width && (strpbrk(p->draft,"\r\n") || rf_text_measure(p->draft,COMPOSE_FONT,0)>width-24);
    if (expand!=p->composer.expanded || (!p->composer.moving && p->composer.phase!=expand)) {
      p->composer.expanded=expand;
      p->composer.from=p->composer.phase;
      p->composer.started=now;
      p->composer.moving=1;
    }
  }
  if (!p->composer.moving) return;
  int old_area=area_height(app);
  double t=app->animate_feedback && !app->background && mess_grow(app) ?
    fmin(1.,(now-p->composer.started)/200.) : 1.;
  p->composer.moving=t<1;
  p->composer.phase=p->composer.from+(p->composer.expanded-p->composer.from)*rf_ease_in_out(t);
  chat_resize(app,old_area);
  app->dirty=1;
}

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
  int old_area=area_height(app);
  if (!k->to && !p->writing) {
    /* Resignation ends editing before the first dismissal frame. A new
     * notification can interrupt it at any fraction of the old height. */
    p->composer.moving=p->composer.expanded=0;
    p->composer.measured_width=t==1 ? 0 : -1;
    p->composer.phase=k->from_composer*(1.-t);
  }
  double compact=(double)COMPOSE_BUTTON/app->viewport_h;
  double from=fmax(compact,k->from_editor),to=fmax(compact,k->to_editor);
  app->keyboard_fraction=t==1 ? k->to : k->from+(k->to-k->from)*t;
  app->editor_fraction=t==1 ? k->to_editor : from+(to-from)*t;
  app->height=app->viewport_h-app->viewport_top-(int)round(app->viewport_h*app->keyboard_fraction);
  if (t==1) k->owner=NULL;
  chat_resize(app,old_area);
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
    .from=app->keyboard_fraction,.to=covered,.from_editor=app->editor_fraction,.to_editor=editor,
    .from_composer=p->composer.phase};
  if (!k->duration) keyboard_tick(app,now,1.);
  return k->owner!=NULL;
}
#endif
