/* One point-space layout for the native editor, SDL and hit testing. */
typedef struct {
  SDL_Rect field,send,pair,read,stamps;
  SDL_Point check,smile;
} ComposerLayout;

static int compact_field_width(const App *app)
{
  return app->width-COMPOSE_BUTTON-COMPOSE_PAIR-4*COMPOSE_GAP;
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
  /* Let Send move clear first. Then rotate the pair into the space below
   * it. Split on the longer axis so even mid-turn a tap has one owner. */
  double t=SDL_max(0,extra-side-gap)/(double)(COMPOSE_PAIR-side);
  int turn=(int)round((COMPOSE_PAIR-side)*t);
  int pw=COMPOSE_PAIR-turn,ph=side+turn;
  int x=c.send.x-gap-COMPOSE_PAIR+(int)round(COMPOSE_GROW*t);
  c.field.w=x-2*gap;
  c.pair=(SDL_Rect){x,y+h-ph,pw,ph};
  c.read=c.stamps=c.pair;
  if (pw>ph) {
    c.read.w=pw/2;
    c.stamps.x+=c.read.w; c.stamps.w-=c.read.w;
  } else {
    c.stamps.h=ph/2;
    c.read.y+=c.stamps.h; c.read.h-=c.stamps.h;
  }
  /* Move the upright glyphs continuously across the change of axis. */
  int dx=(int)round(COMPOSE_PAIR/4*(1.-t)),dy=(int)round(COMPOSE_PAIR/4*t);
  c.check=(SDL_Point){x+pw/2-dx,c.pair.y+ph/2+dy};
  c.smile=(SDL_Point){x+pw/2+dx,c.pair.y+ph/2-dy};
  return c;
}
