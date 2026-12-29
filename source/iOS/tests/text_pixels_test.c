#include "../text_pixels.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Reference: the old unpremultiply and bounds passes, then SDL's surface
 * conversion if the renderer wants little-endian RGBA rather than BGRA. */
static void compare_pixels(const Uint32 *raster, int stride, int w, int h,
                           SDL_Rect expected_ink, Uint32 format, int aligned)
{
  const int pitch = stride * (int)sizeof(Uint32);
  const size_t bytes = (size_t)pitch * h;
  Uint32 *actual = malloc(bytes), *straight = malloc(bytes), *expected = malloc(bytes);
  assert(actual && straight && expected);
  memcpy(actual, raster, bytes);
  memcpy(straight, raster, bytes);
  memcpy(expected, raster, bytes);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
      straight[y * stride + x] = rf_straight_argb(straight[y * stride + x]);
  SDL_Rect old_ink, new_ink = {-1, -1, -1, -1};
  rf_ink_bounds(&old_ink, straight, pitch, w, h);
  assert(SDL_RectEquals(&old_ink, &expected_ink));
  SDL_Surface *surface = SDL_CreateRGBSurfaceFrom(straight, w, h, 32, pitch,
    0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
  assert(surface);
  SDL_Surface *converted = SDL_ConvertSurfaceFormat(surface, format, 0);
  assert(converted);
  for (int y = 0; y < h; ++y)
    memcpy(expected + y * stride, (const Uint8 *)converted->pixels + y * converted->pitch,
           (size_t)w * sizeof(Uint32));
  rf_text_prepare_pixels(actual, pitch, w, h, format, aligned ? &new_ink : NULL);
  assert(memcmp(actual, expected, bytes) == 0);
  assert(!aligned || SDL_RectEquals(&old_ink, &new_ink));
  SDL_FreeSurface(converted);
  SDL_FreeSurface(surface);
  free(expected);
  free(straight);
  free(actual);
}

static void test_sparse_raster(Uint32 format)
{
  /* Odd width and padded rows; model faint AA, distinct color channels (e.g.
   * emoji), opaque ink, and transparent margins on both axes. */
  const Uint32 raster[5][6] = {
    {0x1f011f10, 0,          0,          0, 0,          0xfefefefe},
    {0,          0,          0,          0, 0x20102007, 0xfefefefe},
    {0,          0,          0xffc0803f, 0, 0,          0xfefefefe},
    {0,          0x8060133f, 0,          0, 0,          0xfefefefe},
    {0,          0,          0,          0, 0x01000100, 0xfefefefe},
  };
  compare_pixels(&raster[0][0], 6, 5, 5, (SDL_Rect){1, 1, 4, 3}, format, 1);
  compare_pixels(&raster[0][0], 6, 5, 5, (SDL_Rect){1, 1, 4, 3}, format, 0);
  const Uint32 faint[] = {0, 0x00001234, 0x01000100, 0x1f0f001f};
  compare_pixels(faint, 4, 4, 1, (SDL_Rect){0}, format, 1);
}

static void test_all_alpha_levels(Uint32 format)
{
  Uint32 *raster = malloc(256u * 256u * sizeof *raster);
  assert(raster);
  /* Every valid premultiplied (alpha, channel) pair occurs in each channel,
   * with different permutations to expose channel-order errors. */
  for (Uint32 a = 0; a < 256; ++a)
    for (Uint32 x = 0; x < 256; ++x) {
      Uint32 r = x % (a + 1), g = (x + 29) % (a + 1), b = a - r;
      raster[a * 256 + x] = (a << 24) | (r << 16) | (g << 8) | b;
    }
  compare_pixels(raster, 256, 256, 256, (SDL_Rect){0, 32, 256, 224}, format, 1);
  free(raster);
}

static void test_legacy_formats(void)
{
  /* The first alpha format selected by SDL 2.0.3's surface path. */
  const SDL_RendererInfo gles1 = {.num_texture_formats = 1,
    .texture_formats = {SDL_PIXELFORMAT_ABGR8888}};
  const SDL_RendererInfo gles2 = {.num_texture_formats = 4,
    .texture_formats = {SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_ARGB8888,
                        SDL_PIXELFORMAT_RGB888, SDL_PIXELFORMAT_BGR888}};
  const SDL_RendererInfo software = {.num_texture_formats = 8,
    .texture_formats = {SDL_PIXELFORMAT_RGB555, SDL_PIXELFORMAT_RGB565, SDL_PIXELFORMAT_RGB888,
                        SDL_PIXELFORMAT_BGR888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGBA8888,
                        SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_BGRA8888}};
  assert(rf_text_upload_format(&gles1) == SDL_PIXELFORMAT_ABGR8888);
  assert(rf_text_upload_format(&gles2) == SDL_PIXELFORMAT_ABGR8888);
  assert(rf_text_upload_format(&software) == SDL_PIXELFORMAT_ARGB8888);
}

static void test_upload_and_blend(void)
{
  SDL_Surface *target = SDL_CreateRGBSurface(0, 10, 6, 32,
    0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
  assert(target);
  SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(target);
  assert(renderer);
  Uint32 raster[] = {0, 0x80604020, 0xff123456, 0x20100801, 0x40102030, 0};
  Uint32 reference[6];
  for (int i = 0; i < 6; ++i) reference[i] = rf_straight_argb(raster[i]);
  assert(reference[1] == 0x80bf8040u);
  SDL_Surface *surface = SDL_CreateRGBSurfaceFrom(reference, 3, 2, 32, 12,
    0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
  assert(surface);
  SDL_Texture *old = SDL_CreateTextureFromSurface(renderer, surface);
  SDL_Texture *new = rf_text_upload(renderer, raster, 12, 3, 2, NULL);
  assert(old && new);
  SDL_BlendMode blend;
  int w, h, access;
  assert(SDL_QueryTexture(new, NULL, &access, &w, &h) == 0);
  assert(access == SDL_TEXTUREACCESS_STATIC && w == 3 && h == 2);
  assert(SDL_GetTextureBlendMode(new, &blend) == 0 && blend == SDL_BLENDMODE_BLEND);
  Uint32 old_frame[60], new_frame[60];
  for (int i = 0; i < 2; ++i) {
    SDL_Texture *texture = i == 0 ? old : new;
    assert(SDL_SetRenderDrawColor(renderer, 37, 25, 19, 255) == 0);
    assert(SDL_RenderClear(renderer) == 0);
    assert(SDL_SetTextureAlphaMod(texture, 159) == 0);
    assert(SDL_RenderCopy(renderer, texture, NULL, &(SDL_Rect){2, 1, 6, 4}) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_ARGB8888,
                                i == 0 ? old_frame : new_frame, 40) == 0);
  }
  assert(memcmp(old_frame, new_frame, sizeof old_frame) == 0);
  SDL_FreeSurface(surface);
  SDL_DestroyRenderer(renderer);
  SDL_FreeSurface(target);
}

int main(void)
{
  test_legacy_formats();
  test_sparse_raster(SDL_PIXELFORMAT_ARGB8888);
  test_sparse_raster(SDL_PIXELFORMAT_ABGR8888);
  test_all_alpha_levels(SDL_PIXELFORMAT_ARGB8888);
  test_all_alpha_levels(SDL_PIXELFORMAT_ABGR8888);
  test_upload_and_blend();
  puts("Core Text pixel transfer tests passed");
  return 0;
}
