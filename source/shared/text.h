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

/* Shape UTF-8 with system fallback. Apply ink to ordinary glyphs, preserving
 * intrinsic emoji colors. Caller owns the texture. Render thread only. */
SDL_Texture *rf_text_bake(SDL_Renderer *renderer, const char *text,
                          int size, int width, int lines, int bold, SDL_Color ink, float scale);

#endif
