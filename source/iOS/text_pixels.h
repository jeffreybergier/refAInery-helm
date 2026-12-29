#ifndef RF_IOS_TEXT_PIXELS_H
#define RF_IOS_TEXT_PIXELS_H

#include "text.h"

static inline Uint32 rf_text_upload_format(const SDL_RendererInfo *info)
{
  /* SDL 2.0.3's GLES1/2 use ABGR8888 (RGBA bytes on iOS); software
   * prefers ARGB8888. Match the old surface upload's native format. */
  for (Uint32 i = 0; i < info->num_texture_formats; ++i) {
    Uint32 format = info->texture_formats[i];
    if (format == SDL_PIXELFORMAT_ABGR8888 || format == SDL_PIXELFORMAT_ARGB8888) return format;
  }
  return SDL_PIXELFORMAT_ARGB8888;
}

/* Quartz writes premultiplied ARGB words. Use SDL's straight-alpha blend
 * without losing colored glyphs or changing antialiasing. Inspect alpha in
 * the same pass: neither unpremultiplying nor swapping red/blue changes it. */
static inline void rf_text_prepare_pixels(Uint32 *pixels, int pitch, int w, int h,
                                          Uint32 format, SDL_Rect *bounds)
{
  int swap = format == SDL_PIXELFORMAT_ABGR8888;
  int left = w, top = h, right = -1, bottom = -1;
  for (int y = 0; y < h; ++y) {
    Uint32 *row = (Uint32 *)((Uint8 *)pixels + (size_t)y * pitch);
    for (int x = 0; x < w; ++x) {
      Uint32 pixel = row[x];
      if (!pixel) continue;
      if (bounds && (pixel >> 24) >= 32) {
        if (x < left) left = x;
        if (x > right) right = x;
        if (y < top) top = y;
        bottom = y;
      }
      pixel = rf_straight_argb(pixel);
      if (swap) pixel = (pixel & 0xff00ff00u) | ((pixel & 0xff0000u) >> 16) | ((pixel & 0xffu) << 16);
      row[x] = pixel;
    }
  }
  if (bounds) *bounds = right < 0 ? (SDL_Rect){0} : (SDL_Rect){left, top, right-left+1, bottom-top+1};
}

static inline SDL_Texture *rf_text_upload(SDL_Renderer *renderer, Uint32 *pixels,
                                          int pitch, int w, int h, SDL_Rect *bounds)
{
  SDL_RendererInfo info;
  if (SDL_GetRendererInfo(renderer, &info) < 0) return NULL;
  Uint32 format = rf_text_upload_format(&info);
  SDL_Texture *texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STATIC, w, h);
  if (!texture) return NULL;
  rf_text_prepare_pixels(pixels, pitch, w, h, format, bounds);
  if (SDL_UpdateTexture(texture, NULL, pixels, pitch) < 0 ||
      SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND) < 0) {
    SDL_DestroyTexture(texture);
    return NULL;
  }
  return texture;
}

#endif
