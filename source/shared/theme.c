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
  if (f->shell) SDL_FreeSurface(f->shell);
  *f = (RFFactory){0};
}

static SDL_Surface *factory_surface(int height)
{
  SDL_Surface *surface = SDL_CreateRGBSurface(0,ROOM_W,height,32,0xff0000,0xff00,0xff,0xff000000);
  if (surface && SDL_SetSurfaceBlendMode(surface,SDL_BLENDMODE_NONE)) {
    SDL_FreeSurface(surface);
    return NULL;
  }
  return surface;
}

static void factory_materials(const RFTheme *theme)
{
  cleanroom = theme == &rf_cleanroom;
  pitch = cleanroom ? .08 : .17;
  p = cleanroom ? (Materials){0x142a41,0x005fe1,0xe8f1fc,0xfaffff,0x466187,0x91b8ee,0x459aff,0xb7efff,0xffffff}
                 : (Materials){0xfff6ea,0xffa378,0x635578,0x554469,0x22213d,0x5483a0,0xeb8067,0xffb576,0xffdb89};
}

static int factory_upload(RFFactory *f, SDL_Rect patch)
{
  const Uint8 *pixels = f->surface->pixels;
  int pitch = f->surface->pitch;
  return SDL_UpdateTexture(f->texture,&patch,pixels + patch.y*pitch + patch.x*4,pitch);
}

/* Linear upscaling can sample a texel across an internal slot boundary.
 * Seed both sides of each seam with the backdrop even for unpainted rooms. */
static int factory_seams(RFFactory *f, SDL_Color soot)
{
  Uint32 pixel = SDL_MapRGBA(f->surface->format,soot.r,soot.g,soot.b,soot.a);
  for (int room=1;room<RF_ROOM_COUNT;room++) {
    SDL_Rect seam = {0,room*ROOM_H-1,ROOM_W,2};
    if (SDL_FillRect(f->surface,&seam,pixel) || factory_upload(f,seam)) return 0;
  }
  return 1;
}

/* All rooms share the same static shell. Bake it in the first atlas slot
 * before publishing any rooms for this theme, then reuse that backdrop. */
static int factory_prepare(RFFactory *f, SDL_Renderer *renderer, const RFTheme *theme)
{
  if (f->theme == theme) return 1;
  if (!f->texture) {
    f->shell = factory_surface(ROOM_H);
    f->surface = factory_surface(ROOM_H*RF_ROOM_COUNT);
    if (f->surface) f->brush = SDL_CreateSoftwareRenderer(f->surface);
    /* SDL 2.0.3 can upload the whole texture when unlocking a streaming
     * fallback format. We use rect updates and need no lock/shadow buffer. */
    if (f->brush) f->texture = SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,
                                                 SDL_TEXTUREACCESS_STATIC,ROOM_W,ROOM_H*RF_ROOM_COUNT);
  }
  if (!f->surface || !f->brush || !f->texture || !f->shell) {
    rf_factory_clear(f);
    return 0;
  }
  SDL_Rect frame = {0,0,ROOM_W,ROOM_H};
  factory_materials(theme);
  brush = f->brush;
  base_y = 0;
  SDL_SetRenderDrawBlendMode(brush,SDL_BLENDMODE_NONE);
  rf_fill(brush,frame,theme->soot);
  shell();
  SDL_RenderPresent(brush);
  brush = NULL;
  SDL_SetClipRect(f->surface,NULL);
  if (SDL_BlitSurface(f->surface,&frame,f->shell,NULL) || !factory_seams(f,theme->soot)) {
    rf_factory_clear(f);
    return 0;
  }
  f->theme = theme;
  f->ready = 0;
  return 1;
}

static int factory_paint(RFFactory *f, int room, Uint32 phase)
{
  unsigned bit = 1u << room;
  int ready = (f->ready & bit) != 0;
  if (ready && (f->phase[room] == phase || (room == RF_ROOM_BUNK && f->theme == &rf_cleanroom))) return 1;
  factory_materials(f->theme);

  SDL_Rect patch = {0,0,ROOM_W,ROOM_H};
  base_y = 0;
  if (ready && room == RF_ROOM_BUNK) {
    /* Nothing in the bunk furnishings reaches the wheel on the left wall.
     * Restore and upload just the wheel's footprint, not the beds again. */
    Point hub = wall_wheel_center();
    int r = 2*(WALL_WHEEL_RADIUS+2);
    patch = (SDL_Rect){sx(hub.x)-r,sy(hub.y)-r,2*r+1,2*r+1};
  } else if (ready) {
    /* Conservative motion bounds in 720x460 artwork coordinates. The
     * hall lights/plants and REC lamp/steam/plant stay inside the middle
     * band, including the wall wheel. FLOOR's smoke reaches higher than
     * the Cleanroom conveyor and arm. Keep full rows (no GLES repacking). */
    int top = room==RF_ROOM_FLOOR ? (cleanroom ? 152 : 24) : 56;
    int end = room==RF_ROOM_FLOOR ? 384 : 376;
    patch.y = top;
    patch.h = end-top;
  }
  SDL_Rect dst = {patch.x,room*ROOM_H+patch.y,patch.w,patch.h};
  /* SDL's software renderer may defer its clip reset until the next draw.
   * A direct blit uses the surface clip immediately and shrinks dst in place. */
  SDL_SetClipRect(f->surface,NULL);
  if (SDL_BlitSurface(f->shell,&patch,f->surface,&dst)) return 0;
  brush = f->brush;
  base_y = room*ROOM_H;
  SDL_RenderSetClipRect(brush,&dst);
  clock_s = rf_motion_factory_seconds(phase);
  if (!cleanroom) wall_wheel(room);
  if (room==RF_ROOM_MESS) hall();
  else if (room==RF_ROOM_FLOOR) floor_room();
  else if (room==RF_ROOM_REC) recreation_room();
  else if (!ready) bunk_room();
  SDL_RenderSetClipRect(brush,NULL);
  SDL_RenderPresent(brush);
  brush = NULL;
  if (factory_upload(f,dst)) {
    f->ready &= ~bit;
    return 0;
  }
  f->ready |= bit;
  f->phase[room] = phase;
  return 1;
}

static void factory_draw(RFFactory *f, SDL_Renderer *renderer, const RFTheme *theme,
                         int room, SDL_Rect dest, Uint32 phase, int snapshot)
{
  if (room<0 || room>=RF_ROOM_COUNT || !factory_prepare(f,renderer,theme)) return;
  if ((!snapshot || !(f->ready & (1u << room))) && !factory_paint(f,room,phase)) return;
  SDL_Rect src = {0,room*ROOM_H,ROOM_W,ROOM_H};
  SDL_RenderCopy(renderer,f->texture,&src,&dest);
}

void rf_factory_draw(RFFactory *f, SDL_Renderer *renderer, const RFTheme *theme,
                     int room, SDL_Rect dest, Uint32 phase)
{
  factory_draw(f,renderer,theme,room,dest,phase,0);
}

void rf_factory_snapshot(RFFactory *f, SDL_Renderer *renderer, const RFTheme *theme,
                         int room, SDL_Rect dest, Uint32 fallback_phase)
{
  factory_draw(f,renderer,theme,room,dest,fallback_phase,1);
}
