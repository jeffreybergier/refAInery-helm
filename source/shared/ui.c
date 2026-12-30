#include "ui.h"
#include "text.h"
#include "icons.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ui_shapes.h"
#ifdef RF_SYSTEM_TEST
extern void rf_observe_control(RFControl c, int dx);
extern void rf_observe_text(const char *text, SDL_Rect r, int size, int pixels);
#endif

static void purge_icons(RFUIContext *ui)
{
  if (ui->progress_circle) SDL_DestroyTexture(ui->progress_circle);
  if (ui->donut) SDL_DestroyTexture(ui->donut);
  ui->progress_circle=ui->donut=NULL;
  for (size_t i=0;i<SDL_arraysize(ui->circles);i++) {
    if (ui->circles[i]) SDL_DestroyTexture(ui->circles[i]);
    ui->circles[i]=NULL;
  }
  for (int i = 0; i < RF_ICON_COUNT; ++i) {
    if (ui->icons[i]) SDL_DestroyTexture(ui->icons[i]);
    ui->icons[i] = NULL;
    if (ui->empty_icons[i]) SDL_DestroyTexture(ui->empty_icons[i]);
    ui->empty_icons[i] = NULL;
  }
}

void rf_ui_begin(RFUIContext *ui, SDL_Renderer *renderer, const RFTheme *theme,
                 unsigned frame, int budget)
{
  ui->renderer = renderer;
  ui->theme = theme;
  /* SDL maps logical points to drawable pixels. Rasterize at that density
   * instead of magnifying a low-resolution glyph texture on every draw. */
  float sx, sy;
  SDL_RenderGetScale(renderer, &sx, &sy);
  float scale = SDL_max(1.f, SDL_min(sx, sy));
  if (scale != ui->scale) purge_icons(ui);
  ui->scale = scale;
  ui->frame = frame;
  ui->bake_budget = budget;
  ui->next_frame = ui->misses = 0;
}

void rf_ui_purge(RFUIContext *ui)
{
  for (int i = 0; i < RF_INK_SLOTS; ++i) {
    RFInk *item = &ui->cache[i];
    if (item->texture) SDL_DestroyTexture(item->texture);
    item->texture = NULL;
    item->bytes = 0;
  }
  purge_icons(ui);
  ui->ink_bytes = 0;
}


/* One reusable, supersampled ring. Draw at texture resolution so a Retina
 * renderer doesn't stretch individual logical pixels into jagged steps. */
void rf_progress_circle(RFUIContext *ui,int x,int y,int radius,double progress,Uint32 now)
{
  enum { max_side=128 };
  int pixels_w=(int)(2*radius*SDL_min(ui->scale,4.f)+.5f);
  int side=SDL_max(64,SDL_min(pixels_w,max_side));
  int previous;
  if (ui->progress_circle && (SDL_QueryTexture(ui->progress_circle,NULL,NULL,&previous,NULL) || previous!=side)) {
    SDL_DestroyTexture(ui->progress_circle);
    ui->progress_circle=NULL;
  }
  if (!ui->progress_circle) {
    ui->progress_circle=SDL_CreateTexture(ui->renderer,SDL_PIXELFORMAT_ABGR8888,SDL_TEXTUREACCESS_STREAMING,side,side);
    if (!ui->progress_circle) return;
    SDL_SetTextureBlendMode(ui->progress_circle,SDL_BLENDMODE_BLEND);
  }
  Uint32 pixels[max_side*max_side];
  memset(pixels,0,side*side*sizeof *pixels);
  const double turn=6.283185307179586;
  double start=progress<0 ? (now%1080)/1080. : 0.;
  double half=turn*.5*(progress<0 ? .27 : fmin(progress,1.));
  double dx=sin(turn*start+half),dy=-cos(turn*start+half),edge=cos(half);
  for (int j=0;j<side;j++) for (int i=0;i<side;i++) {
    double u=i+.5-side/2, v=j+.5-side/2, distance=sqrt(u*u+v*v);
    double alpha=side/16.-fabs(distance-side*7./16.);
    if (alpha<=0.) continue;
    SDL_Color c=u*dx+v*dy>distance*edge ? ui->theme->brass : ui->theme->edge;
    Uint32 a=(Uint32)(fmin(alpha,1.)*(255-ui->texture_fade));
    pixels[j*side+i]=(a<<24)|((Uint32)c.b<<16)|((Uint32)c.g<<8)|c.r;
  }
  SDL_Rect box={x-radius,y-radius,2*radius,2*radius};
  if (!SDL_UpdateTexture(ui->progress_circle,NULL,pixels,side*sizeof(Uint32)))
    SDL_RenderCopy(ui->renderer,ui->progress_circle,NULL,&box);
}

typedef enum { INK, DIM, BRASS, SIGNAL } Tone;
typedef struct { int size, bold; Tone tone; } Font;
static const Font fonts[] = {
  [RF_LARGE_TITLE] = { 29, 1, INK }, [RF_CARD_SMALL] = { 16, 1, BRASS },
  [RF_NAV_TITLE] = { 22, 1, BRASS }, [RF_PANEL_TITLE] = { 18, 1, BRASS },
  [RF_ROW_TITLE] = { 17, 1, INK }, [RF_HEADLINE] = { 16, 1, INK },
  [RF_DETAIL_TITLE] = { 14, 1, INK }, [RF_BODY] = { 15, 0, INK },
  [RF_BODY_MUTED] = { 15, 0, DIM }, [RF_NOTE] = { 14, 0, INK },
  [RF_NOTE_MUTED] = { 14, 0, DIM }, [RF_DETAIL] = { 13, 0, INK },
  [RF_CAPTION] = { 12, 0, DIM }, [RF_CAPTION_ALERT] = { 12, 0, BRASS },
  [RF_FOOTNOTE] = { 11, 0, DIM },
  [RF_FOOTER] = { 11, 1, SIGNAL }, [RF_ACCENT] = { 13, 1, BRASS },
  [RF_SIGNAL] = { 13, 1, SIGNAL }
};

void rf_label(RFUIContext *ui, const char *text, int x, int y, int width,
              int lines, RFTextStyle style)
{
  const RFTheme *t = ui->theme;
  SDL_Color colors[] = { t->ink, t->dim, t->brass, t->signal };
  Font font = fonts[style];
  rf_text_draw(ui, text, x, y, width, font.size, lines, font.bold, colors[font.tone]);
}

typedef struct { int left, top, right, size, bold; } Metrics;
static const Metrics metrics[] = {
  [RF_BUTTON]     = { 12, 8, 9, 13, 1 },
  [RF_COMPACT]    = { 10, 9, 8, 12, 1 },
  [RF_FIELD]      = { 12, 8, 15, 14, 0 },
  [RF_SEARCH]     = { 12, 8, 16, 13, 0 },
  [RF_SELECTOR]   = { 7, 8, 17, 12, 1 },
  [RF_CHECKBOX]   = { 21, 8, 4, 12, 1 }
};

enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT, ALIGN_RUN };
static int draw_text(RFUIContext *, const char *, int x, int y, int width,
                     int size, int lines, int bold, SDL_Color, int alignment);

void rf_text_icon(RFUIContext *ui,const char *label,int x,int y,int width,int size,int bold,SDL_Color ink,RFIcon icon)
{
  enum { gap = 4 };
  int side = rf_icon_size(icon);
  if (width <= side + gap) {
    rf_text_draw(ui, label, x, y, width, size, 1, bold, ink);
    return;
  }
  /* Reserve the suffix before shaping the label. Position it from the cached
   * ink edge in the middle of the one-line advance (size + 5). */
  int advance = draw_text(ui,label,x,y,width-side-gap,size,1,bold,ink,ALIGN_RUN);
  if (advance) rf_icon(ui,icon,x+advance+gap+side/2,y+(size+5)/2,ink);
}

RFState rf_control(RFControls *pass, RFControl c)
{
  SDL_Rect box = c.frame;
  RFUIContext *ui = pass->paint;
  if (!ui) {
    /* The iOS preview pins SDL 2.0.3, before SDL_PointInRect. */
    int inside = pass->x >= box.x && pass->x < box.x + box.w &&
                 pass->y >= box.y && pass->y < box.y + box.h;
    if (!c.disabled && (pass->find_id ? c.id == pass->find_id : inside)) {
      pass->result = c.id;
      pass->frame = box;
    }
    return RF_STATE_NORMAL;
  }
#ifdef RF_SYSTEM_TEST
  rf_observe_control(c, pass->dx);
#endif
  RFState state = c.disabled ? RF_STATE_NORMAL :
    c.selected || pass->pressed == c.id ? RF_STATE_PRESSED :
    pass->hover == c.id ? RF_STATE_HOVER : RF_STATE_NORMAL;
  if (c.style == RF_CUSTOM) return state;
  const RFTheme *t = ui->theme;
  box.x += pass->dx;
  if (c.style == RF_NAVIGATION) {
    if (state != RF_STATE_NORMAL) {
      SDL_Color tint = t->brass;
      tint.a = state == RF_STATE_PRESSED ? 92 : 46;
      SDL_BlendMode previous = SDL_BLENDMODE_NONE;
      SDL_GetRenderDrawBlendMode(ui->renderer, &previous);
      SDL_SetRenderDrawBlendMode(ui->renderer, SDL_BLENDMODE_BLEND);
      rf_fill(ui->renderer, (SDL_Rect){ box.x+2, box.y+2, box.w-4, box.h-4 }, tint);
      SDL_SetRenderDrawBlendMode(ui->renderer, previous);
    }
    rf_icon(ui, RF_ICON_BACK, box.x + box.w/2, box.y + box.h/2,
            state == RF_STATE_NORMAL ? t->brass : t->ink);
    return state;
  }
  rf_plate(ui->renderer, box, t, state);
  Metrics m = metrics[c.style];
  SDL_Color color = c.disabled || c.placeholder ? t->dim :
    !m.bold ? t->ink : t->brass;
  if (c.style == RF_SELECTOR || c.style == RF_CHECKBOX) {
    int cy = box.y + box.h / 2;
    if (box.w < 78) m.size = 11;
    if (c.style == RF_SELECTOR) rf_icon(ui,RF_ICON_CARET,box.x+box.w-10,cy,color);
    else {
      if (c.selected) color=t->signal;
      rf_icon(ui,c.selected ? RF_ICON_BOX_CHECKED : RF_ICON_BOX,box.x+12,cy,color);
    }
  }
  if (c.icon_label) rf_text_icon(ui,c.icon_label,box.x+m.left,box.y+m.top,box.w-m.left-m.right,
                                 m.size,m.bold,color,c.trailing_icon);
  else rf_text_draw(ui, c.title, box.x + m.left, box.y + m.top,
                    box.w - m.left - m.right, m.size, c.style == RF_FIELD && box.h >= 75 ? 3 : 1, m.bold, color);
  return state;
}

void rf_button(RFControls *pass, int id, SDL_Rect frame, const char *title)
{
  rf_control(pass, (RFControl){ .id = id, .frame = frame, .title = title });
}

static void paint_text(RFUIContext *ui, SDL_Texture *texture, int x, int y,
                       const char *text, int size, const SDL_Point *anchor)
{
  int tw, th;
  if (SDL_QueryTexture(texture, NULL, NULL, &tw, &th) != 0) return;
  if (anchor) {
    x-=(int)(anchor->x/ui->scale+0.5f);
    y-=(int)(anchor->y/ui->scale+0.5f);
  } else y-=RF_TEXT_PAD;
  SDL_Rect where = { x, y, (int)(tw / ui->scale + 0.5f),
                     (int)(th / ui->scale + 0.5f) };
  if (ui->texture_fade) SDL_SetTextureAlphaMod(texture,255-ui->texture_fade);
  int result=SDL_RenderCopy(ui->renderer,texture,NULL,&where);
  if (ui->texture_fade) SDL_SetTextureAlphaMod(texture,255);
  if (result!=0) return;
#ifdef RF_SYSTEM_TEST
  rf_observe_text(text, where, size, rf_text_px(size, ui->scale));
#else
  (void)text;
  (void)size;
#endif
}

static void destroy_texture(SDL_Texture *texture)
{
  if (texture) SDL_DestroyTexture(texture);
}

/* Inline runs retain the normal baseline and return their ink advance. */
static int draw_text(RFUIContext *ui, const char *text, int x, int y, int width,
                      int size, int lines, int bold, SDL_Color color, int alignment)
{
  if (!text[0] || width <= 0) return 0;
  RFInk *hit = NULL;
  RFInk *old = NULL;
  size_t pinned = 0;
  for (size_t i = 0; i < RF_INK_SLOTS; ++i) {
    RFInk *item = &ui->cache[i];
    if (item->texture && item->used == ui->frame) pinned += item->bytes;
    else if (!old || !item->texture || (old->texture && item->used < old->used)) old = item;
    if (item->texture && item->scale == ui->scale && item->width == width && item->size == size &&
        item->alignment == alignment && item->lines == lines && item->bold == bold && item->ink.r == color.r &&
        item->ink.g == color.g && item->ink.b == color.b && !strcmp(item->text, text)) {
      hit = item;
      break;
    }
  }
  if (!hit) {
    if (!ui->bake_budget) {
      ui->next_frame = 1;
      return 0;
    }
    ++ui->misses;
    SDL_Rect bounds={0};
    SDL_Texture *texture = rf_text_bake(ui->renderer, text, size, width, lines, bold, color, ui->scale,
                                        alignment ? &bounds : NULL);
    if (!texture) return 0;
    SDL_Point anchor={bounds.x+(alignment==ALIGN_CENTER ? bounds.w/2 : bounds.w),bounds.y+bounds.h/2};
    int tw, th;
    if (SDL_QueryTexture(texture, NULL, NULL, &tw, &th) != 0 || tw <= 0 || th <= 0 ||
        (size_t)tw > RF_TEXT_BYTES / 4 / (size_t)th) { destroy_texture(texture); return 0; }
    size_t bytes = (size_t)tw * th * 4;
    /* Never evict the prefix we just painted. If the working set exceeds
     * the cache, paint the excess once without charging the warm-up budget:
     * retrying those labels next frame would make no progress. */
    if (!old || bytes > RF_TEXT_BYTES - pinned || strlen(text) >= sizeof old->text) {
      paint_text(ui,texture,x,y,text,size,alignment && alignment!=ALIGN_RUN ? &anchor : NULL);
      destroy_texture(texture);
      return (int)(anchor.x/ui->scale+0.5f);
    }
    --ui->bake_budget;
    ui->ink_bytes -= old->bytes;
    destroy_texture(old->texture);
    old->texture = NULL;
    while (ui->ink_bytes + bytes > RF_TEXT_BYTES) {
      RFInk *victim = NULL;
      for (size_t i = 0; i < RF_INK_SLOTS; ++i) {
        RFInk *item = &ui->cache[i];
        if (item->texture && item->used != ui->frame &&
            (!victim || item->used < victim->used)) victim = item;
      }
      if (!victim) break;
      ui->ink_bytes -= victim->bytes;
      destroy_texture(victim->texture);
      victim->texture = NULL;
      victim->bytes = 0;
    }
    old->bytes = bytes;
    ui->ink_bytes += bytes;
    old->texture = texture;
    old->scale = ui->scale;
    old->size = size;
    old->width = width;
    old->lines = lines;
    old->bold = bold;
    old->alignment=alignment;
    old->anchor=anchor;
    old->ink = color;
    (void)snprintf(old->text, sizeof old->text, "%s", text);
    hit = old;
  }
  hit->used = ui->frame;
  paint_text(ui,hit->texture,x,y,text,size,alignment && alignment!=ALIGN_RUN ? &hit->anchor : NULL);
  return (int)(hit->anchor.x/ui->scale+0.5f);
}

void rf_wordmark(RFUIContext *ui, int x, int y)
{
  static const char *const runs[] = { "ref", "AI", "nery" };
  for (int i=0; i<3; ++i) {
    int advance = draw_text(ui,runs[i],x,y,96,fonts[RF_LARGE_TITLE].size,1,1,
                            i==1 ? ui->theme->brass : ui->theme->ink,ALIGN_RUN);
    if (!advance) break;
    x += advance + 1;
  }
}

void rf_text_draw(RFUIContext *ui,const char *text,int x,int y,int width,
                  int size,int lines,int bold,SDL_Color color)
{
  draw_text(ui,text,x,y,width,size,lines,bold,color,ALIGN_LEFT);
}

void rf_toast(RFUIContext *ui,SDL_Rect frame,const char *text)
{
  rf_round_fill(ui,frame,ui->theme->ink,frame.h/2,0);
  draw_text(ui,text,frame.x+frame.w/2,frame.y+frame.h/2,frame.w-40,13,2,1,ui->theme->soot,ALIGN_CENTER);
}

void rf_center_label(RFUIContext *ui,SDL_Rect frame,const char *title,int size,SDL_Color ink)
{
  draw_text(ui,title,frame.x+frame.w/2,frame.y+frame.h/2,frame.w,size,1,1,ink,ALIGN_CENTER);
}

void rf_empty_state(RFUIContext *ui,SDL_Rect frame,RFIcon icon,const char *message)
{
  enum { side=56, gap=12, line=24 };
  int y=frame.y+(frame.h-side-gap-line)/2;
  draw_icon(ui,icon,frame.x+frame.w/2,y+side/2,ui->theme->dim,side,ui->empty_icons);
  rf_center_label(ui,(SDL_Rect){frame.x+16,y+side+gap,frame.w-32,line},message,18,ui->theme->dim);
}

void rf_right_label(RFUIContext *ui,SDL_Rect frame,const char *title,int size,SDL_Color ink)
{
  draw_text(ui,title,frame.x+frame.w,frame.y+frame.h/2,frame.w,size,1,0,ink,ALIGN_RIGHT);
}

/* Inset feedback without reducing the full header hit target. */
void rf_header_link(RFControls *pass,int id,SDL_Rect frame,const char *title,int disabled,int back)
{
  RFState state=rf_control(pass,(RFControl){.id=id,.title=title,.frame=frame,.style=RF_CUSTOM,.disabled=disabled});
  if (!pass->paint) return;
  const RFTheme *theme=pass->paint->theme;
  frame.x+=pass->dx;
  if (state!=RF_STATE_NORMAL) {
    SDL_Rect tile={frame.x+4,frame.y+5,frame.w-8,frame.h-10};
    rf_round_fill(pass->paint,tile,theme->edge,4,0);
  }
  SDL_Color ink=disabled ? theme->dim : state==RF_STATE_PRESSED ? theme->signal : theme->brass;
  if (back) {
    rf_icon(pass->paint,RF_ICON_PREVIOUS,frame.x+9,frame.y+frame.h/2,ink);
    frame.x+=16; frame.w-=16;
  }
  rf_center_label(pass->paint,frame,title,16,ink);
}

void rf_header_action(RFControls *pass,int id,SDL_Rect frame,const char *title,int disabled)
{
  rf_header_link(pass,id,frame,title,disabled,0);
}
