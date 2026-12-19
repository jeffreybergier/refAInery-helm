#include "theme.h"

const RFTheme rf_foundry = {
  { 25, 21, 17, 255 }, { 51, 39, 29, 255 }, { 115, 81, 48, 255 },
  { 234, 173, 87, 255 }, { 17, 14, 11, 255 }, { 248, 230, 203, 255 },
  { 197, 166, 131, 255 }, { 121, 211, 172, 255 }
};
const RFTheme rf_blueprint = {
  { 15, 27, 41, 255 }, { 24, 51, 72, 255 }, { 56, 99, 125, 255 },
  { 135, 210, 244, 255 }, { 11, 19, 30, 255 }, { 236, 246, 255, 255 },
  { 160, 188, 215, 255 }, { 214, 232, 121, 255 }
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

static SDL_Color blend(SDL_Color a, SDL_Color b, int t)
{
  SDL_Color out;
  out.r = (Uint8)(a.r + ((int)b.r - a.r) * t / 256);
  out.g = (Uint8)(a.g + ((int)b.g - a.g) * t / 256);
  out.b = (Uint8)(a.b + ((int)b.b - a.b) * t / 256);
  out.a = 255;
  return out;
}

void rf_plate(SDL_Renderer *renderer, SDL_Rect rect, const RFTheme *theme,
              RFState state)
{
  SDL_Color fill = theme->plate;
  SDL_Color edge = theme->edge;
  if (state == RF_STATE_PRESSED) {
    fill = blend(theme->plate, theme->dark, 160);
    edge = theme->dark;
  } else if (state == RF_STATE_HOVER) {
    edge = blend(theme->edge, theme->brass, 110);
  }
  rf_fill(renderer, (SDL_Rect){ rect.x + 2, rect.y + 3, rect.w, rect.h }, theme->dark);
  rf_fill(renderer, rect, fill);
  color(renderer, edge);
  (void)SDL_RenderDrawRect(renderer, &rect);
  if (state == RF_STATE_PRESSED) {
    /* Pressed plates lose the top highlight and gain an inset shadow. */
    rf_fill(renderer, (SDL_Rect){ rect.x + 1, rect.y + 1, rect.w - 2, 1 }, theme->dark);
  } else {
    rf_fill(renderer, (SDL_Rect){ rect.x + 1, rect.y + 1, rect.w - 2, 1 }, theme->brass);
  }
  for (int i = 0; i < 2; ++i) {
    int x = i ? rect.x + rect.w - 9 : rect.x + 6;
    rf_fill(renderer, (SDL_Rect){ x, rect.y + 7, 3, 3 }, theme->brass);
    rf_fill(renderer, (SDL_Rect){ x, rect.y + 9, 3, 1 }, theme->dark);
  }
}

void rf_ring(SDL_Renderer *renderer, SDL_Rect rect, SDL_Color tint, Uint8 alpha)
{
  tint.a = alpha;
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
  color(renderer, tint);
  (void)SDL_RenderDrawRect(renderer, &rect);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

SDL_Texture *rf_backdrop(SDL_Renderer *renderer, int width, int height,
                         const RFTheme *theme)
{
  SDL_Surface *surface = SDL_CreateRGBSurface(0, width, height, 32,
    0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
  if (!surface) return NULL;
  Uint32 base = SDL_MapRGB(surface->format, theme->soot.r, theme->soot.g,
                           theme->soot.b);
  Uint32 seam = SDL_MapRGB(surface->format, theme->dark.r, theme->dark.g,
                           theme->dark.b);
  Uint32 fleck = SDL_MapRGB(surface->format, theme->plate.r, theme->plate.g,
                            theme->plate.b);
  (void)SDL_FillRect(surface, NULL, base);
  Uint32 grain = 0x7a4d2211u;
  for (int i = 0; i < 3500; ++i) {
    grain = grain * 1664525u + 1013904223u;
    int x = (int)((grain >> 16) % (Uint32)width);
    grain = grain * 1664525u + 1013904223u;
    int y = (int)((grain >> 16) % (Uint32)height);
    SDL_Rect chip = { x, y, 1 + (int)(grain & 3), 1 };
    (void)SDL_FillRect(surface, &chip, i % 7 ? seam : fleck);
  }
  for (int y = 12; y < height; y += 94) {
    SDL_Rect joint = { 0, y, width, 2 };
    (void)SDL_FillRect(surface, &joint, seam);
  }
  SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, surface);
  SDL_FreeSurface(surface);
  return texture;
}
