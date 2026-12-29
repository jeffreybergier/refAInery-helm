/* Private to ui.c. Rasterize trusted outlines, never parse a font at runtime. */
/* Keep static analysis on our code, not the vendored rasterizer internals. */
#ifndef __clang_analyzer__
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "../deps/stb/stb_truetype.h"
#ifndef __clang_analyzer__
#pragma GCC diagnostic pop
#endif
#include "icon_paths.h"
#include "mail_icon_paths.h"
#include "mail_action_paths.h"
#include "sync_icon_paths.h"
#include "arrows_icon_paths.h"
#include "rec_icon_paths.h"
#include "video_icon_paths.h"
#include "cloud_icon_paths.h"
#include "player_icon_paths.h"
#include "scale_icon_paths.h"

/* Original cell symbols, 24-unit grid, y up. */
#define M(x,y) {x,y,0,0,0,0,STBTT_vmove,0}
#define L(x,y) {x,y,0,0,0,0,STBTT_vline,0}
static stbtt_vertex cell_chat[] = {
  M(3,22),L(21,22),L(24,19),L(24,8),L(21,5),L(10,5),L(3,0),L(3,5),L(0,8),L(0,19),L(3,22),
  M(5,17),L(5,15),L(19,15),L(19,17),L(5,17),
  M(5,12),L(5,10),L(14,10),L(14,12),L(5,12)
};
static stbtt_vertex cell_down[] = {
  M(10,23),L(14,23),L(14,9),L(20,15),L(23,12),L(12,1),L(1,12),L(4,15),L(10,9),L(10,23)
};
static stbtt_vertex cell_check[] = {
  M(0,11),L(3,14),L(9,8),L(21,21),L(24,18),L(9,2),L(0,11)
};
static stbtt_vertex arrow_north_east[] = {
  M(10,23),L(23,23),L(23,10),L(19,10),L(19,16),L(4,1),L(1,4),L(16,19),L(10,19),L(10,23)
};
#undef M
#undef L

typedef struct {
  stbtt_vertex *path;
  int count, points;
  float cx, cy, extent;
} Glyph;

/* Logical size, optical center and longest dimension in font units. */
#define GLYPH(name, size, x, y, span) { fa_##name, SDL_arraysize(fa_##name), size, x, y, span }
static const Glyph glyphs[RF_ICON_COUNT] = {
  [RF_ICON_ROBOT] = GLYPH(robot, 24, 320, 224, 640),
  [RF_ICON_VIDEO_SLASH] = GLYPH(video_slash, 22, 288, 192, 582),
  [RF_ICON_HEADPHONES] = GLYPH(headphones, 22, 224, 208, 480),
  [RF_ICON_SCALE_FILL] = GLYPH(up_right_and_down_left_from_center, 20, 256, 192, 512),
  [RF_ICON_SCALE_FIT] = GLYPH(down_left_and_up_right_to_center, 20, 256, 192, 518),
  [RF_ICON_BACKWARD_FAST] = GLYPH(backward_fast, 22, 256, 192, 512),
  [RF_ICON_FORWARD_FAST] = GLYPH(forward_fast, 22, 256, 192, 512),
  [RF_ICON_PLAY] = GLYPH(play, 20, 210, 192, 480),
  [RF_ICON_PAUSE] = GLYPH(pause, 20, 192, 192, 448),
  [RF_ICON_ROTATE_LEFT] = GLYPH(rotate_left, 22, 256, 192, 562),
  [RF_ICON_ROTATE_RIGHT] = GLYPH(rotate_right, 22, 256, 192, 562),
  [RF_ICON_SUN] = GLYPH(sun, 24, 288, 192, 576),
  [RF_ICON_MOON] = GLYPH(moon, 20, 222, 192, 512),
  [RF_ICON_CLOSE] = GLYPH(close_mark, 16, 192, 192, 392),
  [RF_ICON_NEXT] = GLYPH(chevron, 14, 192, 192, 456),
  [RF_ICON_BACK] = GLYPH(chevron, 22, 192, 192, 456),
  [RF_ICON_DISC] = GLYPH(circle, 36, 256, 192, 512),
  [RF_ICON_HALO] = GLYPH(circle, 16, 256, 192, 512),
  [RF_ICON_SYNC] = GLYPH(arrows_rotate, 20, 256, 192, 512),
  [RF_ICON_WARNING] = GLYPH(warning, 21, 256, 208, 516),
  [RF_ICON_CLOUD_ARROW_DOWN] = GLYPH(cloud_arrow_down, 25, 288, 192, 576),
  [RF_ICON_STOP] = GLYPH(stop, 18, 224, 192, 448),
  [RF_ICON_DOT] = GLYPH(circle, 12, 256, 192, 512),
  [RF_ICON_INBOX] = GLYPH(inbox, 22, 256, 192, 512),
  [RF_ICON_DRAFTS] = GLYPH(drafts, 21, 256, 192, 512),
  [RF_ICON_SENT] = GLYPH(sent, 22, 295, 199, 558),
  [RF_ICON_ARCHIVE] = GLYPH(archive, 22, 256, 192, 512),
  [RF_ICON_JUNK] = GLYPH(junk, 22, 256, 208, 516),
  [RF_ICON_TRASH] = GLYPH(trash, 21, 224, 200, 528),
  [RF_ICON_FOLDER] = GLYPH(folder, 20, 256, 208, 512),
  [RF_ICON_CHAT] = {cell_chat, SDL_arraysize(cell_chat), 22, 12, 12, 24},
  [RF_ICON_DOWN] = {cell_down, SDL_arraysize(cell_down), 20, 12, 12, 24},
  [RF_ICON_CHECK] = {cell_check, SDL_arraysize(cell_check), 17, 12, 12, 24},
  [RF_ICON_NORTH_EAST] = {arrow_north_east, SDL_arraysize(arrow_north_east), 9, 12, 12, 24},
  [RF_ICON_NEWS] = {rec_news, SDL_arraysize(rec_news), 22, 12, 12, 24},
  [RF_ICON_CLOCK] = {rec_clock, SDL_arraysize(rec_clock), 20, 12, 12, 24},
  [RF_ICON_REPLY] = GLYPH(reply, 22, 255, 201, 515),
  [RF_ICON_FORWARD] = GLYPH(forward, 22, 258, 201, 515),
  [RF_ICON_OPEN_MAIL] = GLYPH(open_mail, 20, 256, 224, 512),
  [RF_ICON_CLOSED_MAIL] = GLYPH(closed_mail, 21, 256, 192, 512),
};
#undef GLYPH

int rf_icon_size(RFIcon icon) { return glyphs[icon].points; }

static SDL_Texture *bake_icon(SDL_Renderer *renderer, const Glyph *g, int pixels)
{
  unsigned char *alpha = SDL_calloc((size_t)pixels, (size_t)pixels);
  if (!alpha) return NULL;
  stbtt__bitmap bitmap = { pixels, pixels, pixels, alpha };
  float scale = pixels / g->extent;
  stbtt_Rasterize(&bitmap, .2f, g->path, g->count, scale, scale,
                  pixels*.5f - g->cx*scale, pixels*.5f + g->cy*scale, 0, 0, 1, NULL);
  SDL_Surface *mask = SDL_CreateRGBSurface(0, pixels, pixels, 32,
    0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
  SDL_Texture *texture = NULL;
  if (mask) {
    for (int y = 0; y < pixels; ++y) {
      Uint32 *row = (Uint32 *)((Uint8 *)mask->pixels + y * mask->pitch);
      for (int x = 0; x < pixels; ++x) row[x] = ((Uint32)alpha[y*pixels + x] << 24) | 0xffffff;
    }
    texture = SDL_CreateTextureFromSurface(renderer, mask);
    SDL_FreeSurface(mask);
  }
  SDL_free(alpha);
  return texture;
}

static void draw_icon(RFUIContext *ui, RFIcon icon, int x, int y, SDL_Color ink,
                      int side, SDL_Texture **cache)
{
  const Glyph *g = &glyphs[icon];
  if (!cache[icon]) {
    int pixels = (int)(side * SDL_min(ui->scale, 4.f) + .5f);
    cache[icon] = bake_icon(ui->renderer, g, pixels);
    if (!cache[icon]) return;
  }
  SDL_Rect dst = {x - side/2, y - side/2, side, side};
  SDL_SetTextureColorMod(cache[icon], ink.r, ink.g, ink.b);
  if (ui->texture_fade) SDL_SetTextureAlphaMod(cache[icon],255-ui->texture_fade);
  if (icon == RF_ICON_BACK)
    SDL_RenderCopyEx(ui->renderer, cache[icon], NULL, &dst, 0, NULL, SDL_FLIP_HORIZONTAL);
  else SDL_RenderCopy(ui->renderer, cache[icon], NULL, &dst);
  if (ui->texture_fade) SDL_SetTextureAlphaMod(cache[icon],255);
}

void rf_icon(RFUIContext *ui, RFIcon icon, int x, int y, SDL_Color ink)
{
  draw_icon(ui,icon,x,y,ink,rf_icon_size(icon),ui->icons);
}
