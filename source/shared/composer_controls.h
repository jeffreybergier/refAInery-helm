/* Chat-only controls. Keep the semantic titles for keyboard and system
 * clients; the native editor owns text, selection and IME while active. */
static SDL_Rect compose_inset(SDL_Rect r,int d)
{
  return (SDL_Rect){r.x+d,r.y+d,r.w-2*d,r.h-2*d};
}

static void compose_action(RFControls *pass,RFControl action,RFIcon icon,SDL_Point center)
{
  RFState state=rf_control(pass,action);
  if (!pass->paint) return;
  RFUIContext *ui=pass->paint;
  const RFTheme *t=ui->theme;
  SDL_Rect b=action.frame;
  b.x+=pass->dx;
  if (state!=RF_STATE_NORMAL)
    rf_round_fill(ui,compose_inset(b,2),state==RF_STATE_PRESSED ? t->edge : t->dark,5,0);
  SDL_Color ink=action.disabled ? chat_mix(t->ink,t->plate,.60) : t->ink;
  rf_icon(ui,icon,pass->dx+center.x,center.y,ink);
}

static void compose_pair(App *app,RFControls *pass,ComposerLayout c,int attached)
{
  Pane *p=app->pane;
  int disabled=!p->read_target[0];
#ifdef RF_NOC_CLIENT
  disabled |= app->noc && rf_noc_worker_busy(app->noc);
#endif
  if (pass->paint) {
    const RFTheme *t=app->theme;
    SDL_Rect b=c.pair;
    b.x+=pass->dx;
    rf_round_fill(pass->paint,b,t->edge,7,0);
    rf_round_fill(pass->paint,compose_inset(b,1),t->plate,6,0);
    if (b.w==COMPOSE_PAIR || b.h==COMPOSE_PAIR) {
      SDL_Rect line=b.w>b.h ? (SDL_Rect){b.x+b.w/2,b.y+6,1,b.h-12} :
                              (SDL_Rect){b.x+6,b.y+b.h/2,b.w-12,1};
      rf_fill(app->renderer,line,t->edge);
    }
  }
  compose_action(pass,(RFControl){.id=ELEM_MESS_READ,.frame=c.read,.style=RF_CUSTOM,
    .title="Read",.disabled=disabled},RF_ICON_CHECK,c.check);
  compose_action(pass,(RFControl){.id=attached ? ELEM_PICKERCLEAR : ELEM_PICKER,
    .frame=c.stamps,.style=RF_CUSTOM,.title=attached ? "CLEAR" : "PACKS",
    .disabled=!attached && app->networked && p->image_mode<0},attached ? RF_ICON_CLOSE : RF_ICON_STAMPS,c.smile);
}

static void composer_controls(App *app,RFControls *pass,RFModule module,int live)
{
  Pane *p=app->pane;
  ComposerLayout c=composer_layout(app);
  int attached=live && p->artwork[0],ready=live && compose_ready(app);
  const char *prompt=module==RF_MESS ? "Write a message" :
    p->steer ? "Steer instruction" : p->session_managed ? "Write a reply" : "Write a follow-up";
  if (attached) prompt="Sticker attached";
#ifdef RF_PLATFORM_EDITOR
  else if (live && p->writing) prompt="";
#endif
  else if (live && p->draft[0]) prompt=p->draft;
  RFState field=rf_control(pass,(RFControl){.id=ELEM_COMPOSER,.frame=c.field,
    .title=prompt,.style=RF_CUSTOM,.disabled=attached});
  RFState send=rf_control(pass,(RFControl){.id=ELEM_QUEUE,.frame=c.send,
    .title=p->steer ? "Steer" : "Send",.style=RF_CUSTOM,.disabled=!ready});
  if (live && mess_actions(app) && !p->picker_view) compose_pair(app,pass,c,attached);
  RFUIContext *ui=pass->paint;
  if (!ui) return;
  const RFTheme *t=ui->theme;
  SDL_Rect b=c.field,s=c.send;
  b.x+=pass->dx; s.x+=pass->dx;
  SDL_Color fill=t==&rf_cleanroom ? t->soot : t->plate;
  rf_round_fill(ui,b,(live && p->writing) || field==RF_STATE_PRESSED ? t->brass : t->edge,8,0);
  SDL_Rect inside=compose_inset(b,1);
  rf_round_fill(ui,inside,chat_mix(fill,t->edge,.42),7,0);
  ++inside.y; --inside.h;
  rf_round_fill(ui,inside,fill,7,0);
  int left=11;
  if (attached) {
    RFSendArt art={0};
    SDL_Rect thumb={b.x+6,b.y+5,26,26};
    if (!compose_stamp(p,&art) || chat_pack(app,p->thread,&art,thumb)!=1)
      rf_icon(ui,RF_ICON_IMAGE,thumb.x+13,thumb.y+13,t->dim);
    left=39;
  }
  if (*prompt) rf_text_draw(ui,prompt,b.x+left,b.y+8,b.w-left-8,COMPOSE_FONT,
    p->writing ? SDL_max(1,(b.h-12)/20) : 1,0,attached || p->draft[0] ? t->ink : t->dim);
  SDL_Color button=ready ? t->brass : t->edge;
  if (send!=RF_STATE_NORMAL) button=chat_mix(button,t->ink,send==RF_STATE_PRESSED ? .32 : .15);
  SDL_Color ink=ready ? t->dark : t->dim;
  if (p->steer) {
    rf_round_fill(ui,s,button,s.h/2,0);
    rf_center_label(ui,s,"Steer",14,ink);
  } else {
    rf_circle(ui,s.x+s.w/2,s.y+s.h/2,s.w,button);
    rf_icon(ui,RF_ICON_SEND,s.x+s.w/2-1,s.y+s.h/2,ink);
  }
}
