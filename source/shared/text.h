#ifndef RF_TEXT_H
#define RF_TEXT_H

#include <SDL.h>

/* Cairo and Core Graphics premultiply RGB; SDL_BLENDMODE_BLEND expects
 * straight alpha. Canvas getImageData already returns straight RGBA. */
static inline Uint32 rf_straight_argb(Uint32 pixel)
{
  Uint32 a = pixel >> 24;
  if (!a || a == 255) return pixel;
  Uint32 r = (((pixel >> 16) & 255) * 255 + a / 2) / a;
  Uint32 g = (((pixel >> 8) & 255) * 255 + a / 2) / a;
  Uint32 b = ((pixel & 255) * 255 + a / 2) / a;
  return (a << 24) | (r << 16) | (g << 8) | b;
}

/* Vertical overhang belongs to the raster, not the logical line advance. */
#define RF_TEXT_PAD 3
static inline int rf_text_px(int points, float scale)
{
  return (int)(points * scale + 0.5f);
}

/* Only aligned labels request this measurement, once per cached label.
 * All backends supply straight pixels with alpha in the high byte. The
 * raster itself may include line padding or the full field width. */
static inline void rf_ink_bounds(SDL_Rect *bounds,const void *pixels,int pitch,int w,int h)
{
  if (!bounds) return;
  int left=w,top=h,right=-1,bottom=-1;
  for (int y=0;y<h;++y) {
    const Uint32 *row=(const Uint32 *)((const Uint8 *)pixels+y*pitch);
    for (int x=0;x<w;++x) if ((row[x]>>24)>=32) {
      if (x<left) left=x;
      if (x>right) right=x;
      if (y<top) top=y;
      bottom=y;
    }
  }
  *bounds=right<0 ? (SDL_Rect){0} : (SDL_Rect){left,top,right-left+1,bottom-top+1};
}

/* Shape UTF-8 with system fallback. Apply ink to ordinary glyphs, preserving
 * intrinsic emoji colors. Caller owns the texture. Render thread only. */
/* face bits: bold 1, italic 2, fixed pitch 4. Logical pixels. */
int rf_text_measure(const char *text,int size,int face);
SDL_Texture *rf_text_bake(SDL_Renderer *renderer, const char *text,
                          int size, int width, int lines, int bold, SDL_Color ink, float scale, SDL_Rect *bounds);

#endif
