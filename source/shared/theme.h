#ifndef RF_THEME_H
#define RF_THEME_H

#include <SDL.h>

typedef struct {
  SDL_Color soot, plate, edge, brass, dark, ink, dim, signal;
} RFTheme;

typedef enum { RF_STATE_NORMAL = 0, RF_STATE_HOVER, RF_STATE_PRESSED } RFState;

extern const RFTheme rf_foundry;
extern const RFTheme rf_blueprint;

void rf_fill(SDL_Renderer *renderer, SDL_Rect rect, SDL_Color color);
void rf_plate(SDL_Renderer *renderer, SDL_Rect rect, const RFTheme *theme,
              RFState state);
void rf_ring(SDL_Renderer *renderer, SDL_Rect rect, SDL_Color color,
             Uint8 alpha);
SDL_Texture *rf_backdrop(SDL_Renderer *renderer, int width, int height,
                         const RFTheme *theme);

#endif
