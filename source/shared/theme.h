#ifndef RF_THEME_H
#define RF_THEME_H

#include <SDL.h>

typedef struct {
  SDL_Color soot, plate, edge, brass, dark, ink, dim, signal;
} RFTheme;

typedef enum { RF_STATE_NORMAL = 0, RF_STATE_HOVER, RF_STATE_PRESSED } RFState;

extern const RFTheme rf_after_hours;
extern const RFTheme rf_cleanroom;

void rf_fill(SDL_Renderer *renderer, SDL_Rect rect, SDL_Color color);
void rf_round_fill(SDL_Renderer *renderer,SDL_Rect box,SDL_Color color,int radius,int square_bottom);
void rf_plate(SDL_Renderer *renderer, SDL_Rect rect, const RFTheme *theme,
              RFState state);
void rf_ring(SDL_Renderer *renderer, SDL_Rect rect, SDL_Color color,
             Uint8 alpha);
enum { RF_ROOM_MESS, RF_ROOM_FLOOR, RF_ROOM_REC, RF_ROOM_BUNK, RF_ROOM_COUNT };
typedef struct {
  SDL_Texture *texture;
  SDL_Surface *surface, *shell;
  SDL_Renderer *brush;
  const RFTheme *theme;
  Uint32 phase[RF_ROOM_COUNT];
  unsigned ready;
} RFFactory;
void rf_factory_clear(RFFactory *factory);
void rf_factory_draw(RFFactory *factory, SDL_Renderer *renderer, const RFTheme *theme,
                     int room, SDL_Rect dest, Uint32 phase);
/* Reframe the last uploaded room without advancing its ambient phase.
 * A cold room (including after a theme change or purge) uses fallback_phase. */
void rf_factory_snapshot(RFFactory *factory, SDL_Renderer *renderer, const RFTheme *theme,
                         int room, SDL_Rect dest, Uint32 fallback_phase);

#endif
