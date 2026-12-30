/* Run on a Mac with a window server, including the Tiger PPC guest. */
#import <AppKit/AppKit.h>
#include "text.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(int argc, char **argv)
{
  NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
  [NSApplication sharedApplication];
  SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, 200, 100, 32, SDL_PIXELFORMAT_ARGB8888);
  SDL_Renderer *renderer = surface ? SDL_CreateSoftwareRenderer(surface) : NULL;
  SDL_Color ink = {240, 60, 12, 255};
  SDL_Rect bounds;
  SDL_Texture *texture;
  int w, h, x, y, solid = 0, clear = 0, edge = 0;
  (void)argc; (void)argv;
  CHECK(renderer);
  CHECK(rf_text_measure("", 14, 0) == 0);
  CHECK(rf_text_measure("\xff", 14, 0) < 0);
  CHECK(rf_text_measure("日本語", 14, 1) > 0);
  CHECK(rf_text_measure("iiii", 16, 4) == rf_text_measure("WWWW", 16, 4));
  texture = rf_text_bake(renderer, "MMMM\n日本語 long text", 16, 80, 2, 1, ink, 2, &bounds);
  CHECK(texture && !SDL_QueryTexture(texture, NULL, NULL, &w, &h));
  printf("%dx%d: ink %d,%d %dx%d\n", w, h, bounds.x, bounds.y, bounds.w, bounds.h);
  CHECK(w == 160 && h == 96 && bounds.h > 42 && bounds.x + bounds.w <= w);
  CHECK(!SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE));
  SDL_Rect dst = {0, 0, w, h};
  CHECK(!SDL_RenderCopy(renderer, texture, NULL, &dst));
  SDL_RenderPresent(renderer);
  for (y = 0; y < h; ++y) {
    Uint32 *row = (Uint32 *)((Uint8 *)surface->pixels + y * surface->pitch);
    for (x = 0; x < w; ++x) {
      Uint8 r, g, b, a;
      SDL_GetRGBA(row[x], surface->format, &r, &g, &b, &a);
      if (!a) ++clear;
      if (a == 255 && r > 210 && g < 100 && b < 40) ++solid;
      if (a > 64 && a < 180 && r > 200 && b < 50) ++edge;
    }
  }
  CHECK(solid && clear && edge);
  SDL_DestroyTexture(texture);
  texture = rf_text_bake(renderer, "one two three four five", 14, 45, 2, 2, ink, 1, &bounds);
  CHECK(texture && bounds.h > 19 && bounds.w <= 45);
  SDL_DestroyTexture(texture);
  SDL_DestroyRenderer(renderer);
  SDL_FreeSurface(surface);
  [pool drain];
  puts("PASS: AppKit metrics, wrapped UTF-8, scale, bounds, color and straight alpha");
  return 0;
}
