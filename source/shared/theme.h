#ifndef RF_THEME_H
#define RF_THEME_H

#include <SDL.h>

typedef struct {
  SDL_Color soot, plate, edge, brass, dark, ink, dim, signal;
} RFTheme;

extern const RFTheme rf_foundry;
extern const RFTheme rf_blueprint;

void rf_fill(SDL_Renderer *renderer, SDL_Rect rect, SDL_Color color);
void rf_plate(SDL_Renderer *renderer, SDL_Rect rect, const RFTheme *theme);
SDL_Texture *rf_backdrop(SDL_Renderer *renderer, int width, int height,
                         const RFTheme *theme);

#endif
