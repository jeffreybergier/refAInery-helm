// @relation(RF-SW-HELM-029, scope=line, role=Implementation)
/* One point-space layout for the native editor, SDL and hit testing. */
typedef struct {
  SDL_Rect field,send,pair,read,photo,stamps;
  SDL_Point check,landscape,smile;
} ComposerLayout;

static int photo_slot(const Pane *p)
{ return p->photo_draft.allowed || p->photo_draft.key || p->picking; }

static int compact_field_width(const App *app)
{
  return app->width-2*COMPOSE_BUTTON-(photo_slot(app->pane) ? COMPOSE_PAIR : COMPOSE_BUTTON)-5*COMPOSE_GAP;
}

static ComposerLayout composer_layout(const App *app)
{
  const Pane *p=app->pane;
  int gap=COMPOSE_GAP,side=COMPOSE_BUTTON;
  int y=footer_top(app)+gap,extra=composer_extra(app),h=side+extra;
  int w=p->steer ? 2*side : side;
  ComposerLayout c={.field={gap,y,app->width-w-3*gap,h},
                    .send={app->width-w-gap,y,w,side}};
  if (p->module!=RF_MESS) {
    c.send.y+=extra;
    return c;
  }
  c.read=(SDL_Rect){gap,y,side,side};
  c.check=(SDL_Point){gap+side/2,y+side/2};
  c.field.x+=side+gap;
  /* Let Send move clear before sliding the picker(s) below it. */
  double t=SDL_max(0,extra-side-gap)/(double)(COMPOSE_PAIR-side);
  int pair=photo_slot(p),span=pair ? COMPOSE_PAIR : side;
  int turn=(int)round((span-side)*t);
  int pw=span-turn,ph=side+turn;
  int x=c.send.x-gap-span+(int)round((span+gap)*t);
  c.field.w=SDL_min(x,c.send.x)-gap-c.field.x;
  c.pair=c.stamps=(SDL_Rect){x,y+h-ph,pw,ph};
  if (pair) {
    c.photo=c.pair;
    if (pw>ph) {
      c.photo.w=pw/2;
      c.stamps.x+=c.photo.w; c.stamps.w-=c.photo.w;
    } else {
      c.stamps.h=ph/2;
      c.photo.y+=c.stamps.h; c.photo.h-=c.stamps.h;
    }
  }
  int dx=pair ? (int)round(COMPOSE_PAIR/4*(1.-t)) : 0,dy=pair ? (int)round(COMPOSE_PAIR/4*t) : 0;
  c.landscape=(SDL_Point){x+pw/2-dx,c.pair.y+ph/2+dy};
  c.smile=(SDL_Point){x+pw/2+dx,c.pair.y+ph/2-dy};
  return c;
}
