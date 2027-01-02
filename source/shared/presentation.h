#ifndef HELM_PRESENTATION_H
#define HELM_PRESENTATION_H
/* Two bounded layers: a pane and a covering application presentation.
 * Derive ownership from the feature state so removing a pane also removes
 * its layer. No renderer targets or screen-sized texture snapshots. */
enum { PRESENT_NONE, PRESENT_MENU, PRESENT_ACTIONS, PRESENT_AGENTS,
       PRESENT_PACKS, PRESENT_REPLY, PRESENT_TEXT, PRESENT_STATS,
       PRESENT_SYNC, PRESENT_PLAYER, PRESENT_PHOTO, PRESENT_TRASH, PRESENT_CANCEL, PRESENT_VIDEO, PRESENT_GOAL, PRESENT_FLOOR, PRESENT_FAILED_SEND, PRESENT_IMAGE_ACTION, PRESENT_READ_ALL };

static int pane_layer(const Pane *p)
{
#ifdef RF_HELM_MEDIA
  if (p->video_dialog || p->rec.confirm) return PRESENT_VIDEO;
#endif
  if (p->failed_operation[0]) return PRESENT_FAILED_SEND;
  if (p->confirm_read_all) return PRESENT_READ_ALL;
  if (p->cancel_armed) return PRESENT_CANCEL;
  if (p->mail.confirming) return PRESENT_TRASH;
  if (p->review_image || p->photo[0] || p->mail.image) return PRESENT_PHOTO;
  if (p->image_sources) return PRESENT_ACTIONS;
  if (p->confirm_image) return PRESENT_IMAGE_ACTION;
  if (p->goal_open) return PRESENT_GOAL;
  if (p->list_menu || p->tier_open) return PRESENT_MENU;
  if (p->reader.text) return PRESENT_TEXT;
  if (p->panel.section) return PRESENT_FLOOR;
  if (p->stats_open) return PRESENT_STATS;
  if (p->agents_open) return PRESENT_AGENTS;
  if (p->more_open) return PRESENT_ACTIONS;
  if (p->reply_open) return PRESENT_REPLY;
  return p->picker_view ? PRESENT_PACKS : PRESENT_NONE;
}

static int app_layer(const App *app)
{
#ifdef RF_HELM_MEDIA
  if (app->player.open) return PRESENT_PLAYER;
#endif
  return app->sync_open ? PRESENT_SYNC : PRESENT_NONE;
}

static int reader_height(const App *app)
{
  return app->height-(app->pane->mail.token[0] || app->pane->reader.pages>1 ? 64 : 0);
}

static SDL_Rect sheet_bounds(const App *app)
{
  const Pane *p=app->pane;
  int w=app->width, h=app->height;
  int inset=app->multi ? 10 : 0;
  int large=h-20,small=(int)fmin(large,fmax(286,h*.62));
  int height=p->expanded ? large : small;
  if (p->presentation.resizing) {
    int remaining=(int)round((large-small)*p->presentation.resize_remaining);
    height+=p->expanded ? -remaining : remaining;
  }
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
  return (SDL_Rect){inset,h-height,w-2*inset,height};
}

enum { PICKER_TOP=114 };
static int picker_columns(const App *app)
{
  int width=sheet_bounds(app).w-24;
  return SDL_max(1,SDL_min(8,width/(app->pane->picker_view==2 ? 54 : 94)));
}
/* One unit per header, two per asset row. Leave two spare grid rows in
 * the bounded window for partial rows at either edge. */
static int picker_stride(const App *app)
{
  int rows=RF_PAGE_MAX/picker_columns(app)-2;
  return SDL_max(app->pane->picker_view==2 ? 28 : 42,(app->height+2*rows-1)/(2*rows));
}
static int picker_units(const App *app)
{
  return SDL_max(1,(sheet_bounds(app).h-PICKER_TOP)/picker_stride(app));
}

/* Small corner cuts, matching the two HELM palettes. */
static void surface(App *app,SDL_Rect b,int radius,int square_bottom)
{
  rf_round_fill(&app->ui,b,app->theme->plate,radius,square_bottom);
}

/* Keep the complete source whenever it fits. Bound long metadata at a
 * grapheme boundary before the platform lays it out at the actual width. */
static void heading_copy(char out[RF_TITLE_SIZE],const char *text)
{
  size_t n=strlen(text);
  if (n<RF_TITLE_SIZE) { memcpy(out,text,n+1); return; }
  size_t end=0;
  while (end<n) {
    size_t next=end+text_cluster(text+end,n-end);
    if (next+sizeof "…">RF_TITLE_SIZE) break;
    end=next;
  }
  memcpy(out,text,end);
  strcpy(out+end,"…");
}

/* One navigation bar geometry for stack screens and modal readers. */
static void nav_heading(App *app,SDL_Rect bar,const char *title,int left,int right,const char *subtitle)
{
  int width=bar.w-left-right;
  int two=subtitle && *subtitle && width>=64;
  if (width>0) rf_label(&app->ui,title,bar.x+left,bar.y+(two ? 0 : 9),width,1,RF_NAV_TITLE);
  if (two) rf_label(&app->ui,subtitle,bar.x+left,bar.y+24,width,1,RF_CAPTION);
  rf_fill(app->renderer,(SDL_Rect){bar.x,bar.y+NAV_BAR_H-1,bar.w,1},app->theme->edge);
}

/* Partially visible rows use the same band for hit testing and drawing. */
static int body_begin(App *app,RFControls *pass,SDL_Rect body)
{
  if (body.h<=0) return 0;
  if (pass->paint) SDL_RenderSetClipRect(app->renderer,&body);
  return pass->paint || pass->find_id || (pass->y>=body.y && pass->y<body.y+body.h);
}

static void modal_header(App *app,RFControls *pass,SDL_Rect frame,const char *title,
                         int done,int busy,int quote,const char *subtitle)
{
  if (pass->paint) nav_heading(app,frame,title,quote ? 84 : 16,84,subtitle);
  rf_header_action(pass,done,(SDL_Rect){frame.x+frame.w-80,frame.y,72,NAV_BAR_H},"Done",busy);
  if (quote) rf_header_action(pass,quote,(SDL_Rect){frame.x+8,frame.y,72,NAV_BAR_H},quote==ELEM_PHOTO_FIT ? "Fit" : "Quote",0);
}

/* Keep the header outside the clipped, independently scrolling body. */
static int modal_body_begin(App *app,RFControls *pass,SDL_Rect frame,const char *title,
                            int done,int busy,int quote,const char *subtitle)
{
  modal_header(app,pass,frame,title,done,busy,quote,subtitle);
  frame.y+=NAV_BAR_H;
  frame.h-=NAV_BAR_H;
  return body_begin(app,pass,frame);
}

static void body_end(App *app,RFControls *pass)
{
  if (pass->paint) SDL_RenderSetClipRect(app->renderer,NULL);
}

static int layer_exposed_height(const App *app,const RFPresentation *layer)
{
  return SDL_max(0,app->height-layer->offset);
}

static SDL_Rect layer_begin(App *app,const RFPresentation *layer,int dim)
{
  SDL_Rect viewport;
  SDL_RenderGetViewport(app->renderer,&viewport);
  if (dim) {
    SDL_BlendMode mode=SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(app->renderer,&mode);
    SDL_SetRenderDrawBlendMode(app->renderer,SDL_BLENDMODE_BLEND);
    Uint8 alpha=(Uint8)(RF_BACKDROP_ALPHA*(app->height-layer->offset)/app->height);
    rf_fill(app->renderer,(SDL_Rect){0,0,viewport.w,app->height},(SDL_Color){7,7,17,alpha});
    SDL_SetRenderDrawBlendMode(app->renderer,mode);
  }
  SDL_Rect shifted=viewport;
  shifted.y+=layer->offset;
  /* Fixed presentations yield as a unit. Scrollable bodies apply their
   * own offset inside pinned headers and footers instead. */
  switch (layer->touch.kind) {
    case PRESENT_TEXT: case PRESENT_STATS: case PRESENT_FLOOR: case PRESENT_GOAL: case PRESENT_MENU:
    case PRESENT_ACTIONS: case PRESENT_AGENTS: case PRESENT_PACKS: case PRESENT_SYNC: case PRESENT_PHOTO: break;
    default: shifted.y-=layer->touch.shift; break;
  }
  shifted.h=SDL_max(1,layer_exposed_height(app,layer));
  SDL_RenderSetViewport(app->renderer,&shifted);
  return viewport;
}
#endif
