#include "theme.h"
#include "motion.h"
#include <SDL2_gfxPrimitives.h>
#include <math.h>
#include <stdlib.h>

const RFTheme rf_after_hours = {
  {25,25,44,255}, {39,39,62,255}, {64,64,87,255}, {255,163,120,255},
  {19,19,36,255}, {255,246,234,255}, {191,188,204,255}, {121,215,197,255}
};
const RFTheme rf_cleanroom = {
  {255,255,255,255}, {239,245,253,255}, {212,225,240,255}, {0,95,225,255},
  {245,249,255,255}, {20,42,65,255}, {79,100,124,255}, {0,116,103,255}
};

static void color(SDL_Renderer *renderer, SDL_Color value)
{
  (void)SDL_SetRenderDrawColor(renderer, value.r, value.g, value.b, value.a);
}

void rf_fill(SDL_Renderer *renderer, SDL_Rect rect, SDL_Color value)
{
  color(renderer, value);
  (void)SDL_RenderFillRect(renderer, &rect);
}

void rf_round_fill(SDL_Renderer *renderer,SDL_Rect b,SDL_Color c,int radius,int square_bottom)
{
  int bottom=square_bottom ? 0 : radius;
  rf_fill(renderer,(SDL_Rect){b.x,b.y+radius,b.w,b.h-radius-bottom},c);
  for (int y=0;y<radius;++y) {
    int dx=radius-(int)SDL_sqrt((double)radius*radius-(radius-y-.5)*(radius-y-.5));
    rf_fill(renderer,(SDL_Rect){b.x+dx,b.y+y,b.w-2*dx,1},c);
    if (bottom) rf_fill(renderer,(SDL_Rect){b.x+dx,b.y+b.h-y-1,b.w-2*dx,1},c);
  }
}

void rf_plate(SDL_Renderer *renderer, SDL_Rect rect, const RFTheme *theme, RFState state)
{
  rf_fill(renderer, rect, state == RF_STATE_NORMAL ? theme->plate : theme->edge);
  if (state == RF_STATE_PRESSED)
    rf_fill(renderer, (SDL_Rect){rect.x,rect.y+rect.h-2,rect.w,2}, theme->brass);
}

void rf_ring(SDL_Renderer *renderer, SDL_Rect rect, SDL_Color tint, Uint8 alpha)
{
  tint.a = alpha;
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
  color(renderer, tint);
  (void)SDL_RenderDrawRect(renderer, &rect);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

/* Project all rooms into a single, bounded 2x atlas on the UI thread. The
 * camera uses ordinary texture copies even on SDL 2.0.3. No geometry or
 * graphics context is shared with the network worker. */
enum { ROOM_W = 720, ROOM_H = 460 };
typedef Uint32 Color;
typedef struct { Color ink,accent,deck,wall,deep,metal,trim,glass,lamp; } Materials;
static Materials p;
static int cleanroom, base_y;
static SDL_Renderer *brush;
static Color mix(Color a, Color b, double t)
{
  Color out = 0;
  for (int i=0;i<24;i+=8)
    out |= (Color)(((a>>i)&255)*(1-t)+((b>>i)&255)*t+.5)<<i;
  return out;
}
static Sint16 sx(double x) { return (Sint16)(ROOM_W/2 + (cleanroom ? -2 : 2)*(x-96)); }
static Sint16 sy(double y) { return (Sint16)(base_y + 242 + 2*y); }
#define RGB_OF(k) (Uint8)((k)>>16), (Uint8)((k)>>8), (Uint8)(k)
static void line(double x, double y, double u, double v, double w, Color k)
{
  thickLineRGBA(brush,sx(x),sy(y),sx(u),sy(v),(Uint8)(2*w),RGB_OF(k),255);
}
static void dot(double x, double y, double r, Color k)
{
  filledCircleRGBA(brush,sx(x),sy(y),(Sint16)(2*r),RGB_OF(k),255);
}
#include "rooms.h"
static void face(Point a, Point b, Point d, Point e, Color k)
{
  Sint16 x[] = {sx(a.x),sx(b.x),sx(d.x),sx(e.x)};
  Sint16 y[] = {sy(a.y),sy(b.y),sy(d.y),sy(e.y)};
  filledPolygonRGBA(brush,x,y,4,RGB_OF(k),255);
}
static void oval(Point a, double rx, double ry, Color k, double opacity)
{
  filledEllipseRGBA(brush,sx(a.x),sy(a.y),(Sint16)(2*rx),(Sint16)(2*ry),RGB_OF(k),(Uint8)(255*opacity));
}
static void glow(Point a, double r)
{
  for (int j=10;j>0;j--) oval(a,r*j/10,r*j/10,p.lamp,.08);
}
#undef RGB_OF

void rf_factory_clear(RFFactory *f)
{
  if (f->texture) SDL_DestroyTexture(f->texture);
  if (f->brush) SDL_DestroyRenderer(f->brush);
  if (f->surface) SDL_FreeSurface(f->surface);
  *f = (RFFactory){0};
}

void rf_factory_draw(RFFactory *f, SDL_Renderer *renderer, const RFTheme *theme,
                     int room, SDL_Rect dest, Uint32 phase)
{
  if (room<0 || room>=RF_ROOM_COUNT) return;
  if (!f->texture) {
    f->surface = SDL_CreateRGBSurface(0,ROOM_W,ROOM_H*RF_ROOM_COUNT,32,0xff0000,0xff00,0xff,0xff000000);
    if (f->surface) f->brush = SDL_CreateSoftwareRenderer(f->surface);
    if (f->brush) f->texture = SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,
                                                 SDL_TEXTUREACCESS_STREAMING,ROOM_W,ROOM_H*RF_ROOM_COUNT);
  }
  if (!f->surface || !f->brush || !f->texture) { rf_factory_clear(f); return; }
  if (f->theme != theme || f->phase != phase) {
    brush = f->brush;
    cleanroom = theme == &rf_cleanroom;
    pitch = cleanroom ? .08 : .17;
    p = cleanroom ? (Materials){0x142a41,0x005fe1,0xe8f1fc,0xfaffff,0x466187,0x91b8ee,0x459aff,0xb7efff,0xffffff}
                   : (Materials){0xfff6ea,0xffa378,0x635578,0x554469,0x22213d,0x5483a0,0xeb8067,0xffb576,0xffdb89};
    clock_s = rf_motion_factory_seconds(phase);
    color(brush,theme->soot);
    SDL_RenderClear(brush);
    for (int i=0;i<RF_ROOM_COUNT;i++) {
      base_y = i*ROOM_H;
      shell(i);
      if (i==RF_ROOM_MESS) hall();
      else if (i==RF_ROOM_FLOOR) floor_room();
      else if (i==RF_ROOM_BUNK) bunk_room();
      else recreation_room();
    }
    SDL_RenderPresent(brush);
    brush = NULL;
    if (SDL_UpdateTexture(f->texture,NULL,f->surface->pixels,f->surface->pitch)) return;
    f->theme = theme;
    f->phase = phase;
  }
  SDL_Rect src = {0,room*ROOM_H,ROOM_W,ROOM_H};
  SDL_RenderCopy(renderer,f->texture,&src,&dest);
}
