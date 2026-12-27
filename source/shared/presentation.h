#ifndef HELM_PRESENTATION_H
#define HELM_PRESENTATION_H
/* Two bounded layers: a pane and a covering application presentation.
 * Derive ownership from the feature state so removing a pane also removes
 * its layer. No renderer targets or screen-sized texture snapshots. */
enum { PRESENT_NONE, PRESENT_MENU, PRESENT_ACTIONS, PRESENT_AGENTS,
       PRESENT_PACKS, PRESENT_REPLY, PRESENT_TEXT, PRESENT_STATS,
       PRESENT_SYNC, PRESENT_PHOTO, PRESENT_TRASH, PRESENT_CANCEL };

static int pane_layer(const Pane *p)
{
  if (p->cancel_armed) return PRESENT_CANCEL;
  if (p->mail.confirming) return PRESENT_TRASH;
  if (p->photo[0]) return PRESENT_PHOTO;
  if (p->list_menu || p->tier_open) return PRESENT_MENU;
  if (p->reader.text) return PRESENT_TEXT;
  if (p->stats_open) return PRESENT_STATS;
  if (p->agents_open) return PRESENT_AGENTS;
  if (p->more_open) return PRESENT_ACTIONS;
  if (p->reply_open) return PRESENT_REPLY;
  return p->picker_view ? PRESENT_PACKS : PRESENT_NONE;
}

static int app_layer(const App *app)
{
  /* Only application-level status has no owning content pane. */
  return app->sync_open ? PRESENT_SYNC : PRESENT_NONE;
}

static int reader_height(const App *app)
{
  return app->height-(app->pane->mail.token[0] ? 64 : 0);
}

static SDL_Rect sheet_bounds(const App *app)
{
  const Pane *p=app->pane;
  int w=app->width, h=app->height;
  int inset=app->multi ? 10 : 0;
  int height=p->expanded ? h-20 : (int)fmax(286,h*.62);
  if (p->reply_open) {
    size_t length=strlen(p->reply_body),off=0;
    int lines=0,used;
    do {
      off+=text_run(p->reply_body+off,length-off,w-2*inset-32,&used);
      if (p->reply_body[off]=='\n') ++off;
      ++lines;
    } while (off<length && lines<6);
    height=160+lines*21;
  }
  height=(int)fmin(h-8,height);
  return (SDL_Rect){inset,app->multi ? (h-height)/2 : h-height,w-2*inset,height};
}

static int picker_columns(const App *app) { return app->pane->picker_view==2 ? 3 : 1; }
static int picker_stride(const App *app) { return app->pane->picker_view==2 ? 82 : 48; }
static int picker_row_cap(const App *app)
{
  SDL_Rect s=sheet_bounds(app);
  int rows=(s.h-70-(app->pane->picker_view==2 ? 58 : 8))/picker_stride(app);
  int cols=picker_columns(app);
  return cols*(int)fmin(RF_PAGE_MAX/cols,fmax(1,rows));
}
static SDL_Rect picker_row_box(const App *app,int i)
{
  SDL_Rect s=sheet_bounds(app);
  int cols=picker_columns(app), w=(s.w-24)/cols, h=picker_stride(app);
  return (SDL_Rect){s.x+12+i%cols*w,s.y+66+i/cols*h,w-2,h-2};
}

/* Small corner cuts, matching the two Foundry palettes. */
static void surface(App *app,SDL_Rect b,int radius,int square_bottom)
{
  SDL_Color c=app->theme->plate;
  int bottom=square_bottom ? 0 : radius;
  rf_fill(app->renderer,(SDL_Rect){b.x,b.y+radius,b.w,b.h-radius-bottom},c);
  for (int y=0;y<radius;++y) {
    int dx=radius-(int)sqrt((double)radius*radius-(radius-y-.5)*(radius-y-.5));
    rf_fill(app->renderer,(SDL_Rect){b.x+dx,b.y+y,b.w-2*dx,1},c);
    if (bottom) rf_fill(app->renderer,(SDL_Rect){b.x+dx,b.y+b.h-y-1,b.w-2*dx,1},c);
  }
}

static SDL_Rect layer_begin(App *app,const RFPresentation *layer,int dim)
{
  SDL_Rect viewport;
  SDL_RenderGetViewport(app->renderer,&viewport);
  if (dim) {
    SDL_BlendMode mode=SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(app->renderer,&mode);
    SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_BLEND);
    Uint8 alpha=(Uint8)(136*(app->height-layer->offset)/app->height);
    rf_fill(app->renderer,(SDL_Rect){0,0,viewport.w,app->height},(SDL_Color){7,7,17,alpha});
    SDL_SetRenderDrawBlendMode(app->renderer,mode);
  }
  SDL_Rect shifted=viewport;
  shifted.y+=layer->offset;
  shifted.h=(int)fmax(1,app->height-layer->offset);
  SDL_RenderSetViewport(app->renderer,&shifted);
  return viewport;
}
#endif
