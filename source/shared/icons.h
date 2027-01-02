/* Private to ui.c. Rasterize trusted outlines, never parse a font at runtime. */
/* Keep static analysis on our code, not the vendored rasterizer internals. */
#ifndef __clang_analyzer__
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
/* Tiger's Apple GCC 4.2 cannot push or pop diagnostic state. */
#if defined(__clang__) || __GNUC__ > 4 || (__GNUC__ == 4 && __GNUC_MINOR__ >= 6)
#define RF_STB_DIAGNOSTIC_PUSHED
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#endif
#include "../deps/stb/stb_truetype.h"
#ifdef RF_STB_DIAGNOSTIC_PUSHED
#pragma GCC diagnostic pop
#undef RF_STB_DIAGNOSTIC_PUSHED
#endif
#include "icon_paths.h"
#include "mail_icon_paths.h"
#include "mail_action_paths.h"
#include "ui_icon_paths.h"
#include "arrows_icon_paths.h"
#include "video_icon_paths.h"
#include "cloud_icon_paths.h"
#include "hourglass_icon_paths.h"
#include "composer_icon_paths.h"
#include "player_icon_paths.h"
#include "scale_icon_paths.h"
#include "rec_icon_paths.h"
#include "floor_icon_paths.h"
#include "floor_toolbar_paths.h"

typedef struct {
  stbtt_vertex *path;
  int count, points;
  float cx, cy, extent;
} Glyph;

/* Logical size, optical center and longest dimension in font units. */
/* Monochrome LINE tile. The bubble is a cutout, including on selection. */
#define LM(x,y) {x,y,0,0,0,0,STBTT_vmove,0}
#define LL(x,y) {x,y,0,0,0,0,STBTT_vline,0}
#define LQ(x,y,u,v) {x,y,u,v,0,0,STBTT_vcurve,0}
static stbtt_vertex fa_line[]={
  LM(120,0),LL(392,0),LQ(512,120,512,0),LL(512,392),LQ(392,512,512,512),
  LL(120,512),LQ(0,392,0,512),LL(0,120),LQ(120,0,0,0),
  LM(256,452),LQ(468,278,468,452),LQ(256,52,468,172),LL(231,52),LL(240,109),
  LQ(44,278,44,118),LQ(256,452,44,452),
  LM(91,224),LL(161,224),LL(161,249),LL(117,249),LL(117,332),LL(91,332),LL(91,224),
  LM(174,224),LL(200,224),LL(200,332),LL(174,332),LL(174,224),
  LM(220,224),LL(246,224),LL(246,289),LL(296,224),LL(321,224),LL(321,332),
  LL(295,332),LL(295,267),LL(245,332),LL(220,332),LL(220,224),
  LM(341,224),LL(416,224),LL(416,248),LL(367,248),LL(367,266),LL(410,266),
  LL(410,290),LL(367,290),LL(367,308),LL(416,308),LL(416,332),LL(341,332),LL(341,224)
};
#undef LM
#undef LL
#undef LQ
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
  [RF_ICON_WARNING] = GLYPH(triangle_exclamation, 21, 256, 208, 516),
  [RF_ICON_CLOUD_ARROW_DOWN] = GLYPH(cloud_arrow_down, 25, 288, 192, 576),
  [RF_ICON_STOP] = GLYPH(octagon, 18, 256, 192, 512),
  [RF_ICON_DOT] = GLYPH(circle, 12, 256, 192, 512),
  [RF_ICON_INBOX] = GLYPH(inbox, 22, 256, 192, 512),
  [RF_ICON_DRAFTS] = GLYPH(drafts, 21, 256, 192, 512),
  [RF_ICON_SENT] = GLYPH(sent, 22, 295, 199, 558),
  [RF_ICON_ARCHIVE] = GLYPH(archive, 22, 256, 192, 512),
  [RF_ICON_JUNK] = GLYPH(triangle_exclamation, 22, 256, 208, 516),
  [RF_ICON_TRASH] = GLYPH(trash, 21, 224, 200, 528),
  [RF_ICON_FOLDER] = GLYPH(folder, 20, 256, 208, 512),
  [RF_ICON_LINE] = GLYPH(line, 24, 256, 256, 512),
  [RF_ICON_CHAT] = GLYPH(comment_dots, 22, 255, 191, 514),
  [RF_ICON_DOWN] = GLYPH(arrow_down, 20, 192, 191, 515),
  [RF_ICON_CHECK] = GLYPH(check, 17, 224, 178, 455),
  [RF_ICON_STAMPS] = GLYPH(face_smile, 20, 256, 192, 512),
  [RF_ICON_SEND] = GLYPH(paper_plane, 19, 295, 199, 558),
  [RF_ICON_NORTH_EAST] = GLYPH(external_link, 11, 256, 192, 512),
  [RF_ICON_YOUTUBE] = GLYPH(youtube, 23, 288, 192, 546),
  [RF_ICON_DRIVE] = GLYPH(hard_drive, 21, 224, 192, 448),
  [RF_ICON_STEP] = GLYPH(forward_step, 20, 192, 192, 452),
  [RF_ICON_LIKE] = GLYPH(thumbs_up, 21, 248, 200, 496),
  [RF_ICON_NEWS] = GLYPH(newspaper, 22, 256, 192, 512),
  [RF_ICON_PLUS] = GLYPH(plus, 18, 224, 192, 448),
  [RF_ICON_SEARCH] = GLYPH(magnifying_glass, 18, 256, 192, 518),
  [RF_ICON_ATOM] = GLYPH(atom, 20, 224, 192, 512),
  [RF_ICON_TERMINAL] = GLYPH(terminal, 20, 256, 192, 512),
  [RF_ICON_CLOCK] = GLYPH(clock, 20, 256, 192, 512),
  [RF_ICON_HOURGLASS] = GLYPH(hourglass_half, 22, 192, 192, 512),
  [RF_ICON_CARET] = GLYPH(caret_down, 10, 160, 159, 325),
  [RF_ICON_BOX] = GLYPH(square, 12, 224, 192, 448),
  [RF_ICON_BOX_CHECKED] = GLYPH(square_check, 12, 224, 192, 448),
  [RF_ICON_TASK] = GLYPH(square, 10, 224, 192, 448),
  [RF_ICON_TASK_DONE] = GLYPH(square_check, 10, 224, 192, 448),
  [RF_ICON_GEAR] = GLYPH(gear, 20, 256, 192, 544),
  [RF_ICON_DOWNLOAD] = GLYPH(download, 20, 224, 208, 480),
  [RF_ICON_PODCAST] = GLYPH(podcast, 22, 224, 192, 512),
  [RF_ICON_RSS] = GLYPH(rss, 19, 224, 192, 448),
  [RF_ICON_LIST] = GLYPH(list_ul, 22, 256, 192, 512),
  [RF_ICON_IMAGE] = GLYPH(image, 16, 224, 192, 448),
  [RF_ICON_PREVIOUS] = GLYPH(chevron, 14, 192, 192, 456),
  [RF_ICON_INLINE_NEXT] = GLYPH(chevron, 10, 192, 192, 456),
  [RF_ICON_RECURRING] = GLYPH(rotate_right, 12, 256, 192, 562),
  [RF_ICON_REPLY] = GLYPH(reply, 22, 255, 201, 515),
  [RF_ICON_FORWARD] = GLYPH(forward, 22, 258, 201, 515),
  [RF_ICON_OPEN_MAIL] = GLYPH(open_mail, 20, 256, 224, 512),
  [RF_ICON_CLOSED_MAIL] = GLYPH(closed_mail, 21, 256, 192, 512),
};
#undef GLYPH

int rf_icon_size(RFIcon icon) { return glyphs[icon].points; }

static SDL_Texture *bake_icon(SDL_Renderer *renderer,RFIcon icon,int pixels)
{
  const Glyph *g=&glyphs[icon];
  int mirror=icon==RF_ICON_BACK || icon==RF_ICON_PREVIOUS;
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
      /* Flip at native resolution, before SDL can resample to logical points. */
      for (int x = 0; x < pixels; ++x)
        row[mirror ? pixels-1-x : x] = ((Uint32)alpha[y*pixels + x] << 24) | 0xffffff;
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
  if (!cache[icon]) {
    int pixels = (int)(side * SDL_min(ui->scale, 4.f) + .5f);
    cache[icon] = bake_icon(ui->renderer,icon,pixels);
    if (!cache[icon]) return;
  }
  SDL_Rect dst = {x - side/2, y - side/2, side, side};
  SDL_SetTextureColorMod(cache[icon], ink.r, ink.g, ink.b);
  if (ui->texture_fade) SDL_SetTextureAlphaMod(cache[icon],255-ui->texture_fade);
  SDL_RenderCopy(ui->renderer, cache[icon], NULL, &dst);
  if (ui->texture_fade) SDL_SetTextureAlphaMod(cache[icon],255);
}

void rf_icon(RFUIContext *ui, RFIcon icon, int x, int y, SDL_Color ink)
{
  draw_icon(ui,icon,x,y,ink,rf_icon_size(icon),ui->icons);
}
