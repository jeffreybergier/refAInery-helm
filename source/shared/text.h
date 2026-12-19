#ifndef RF_TEXT_H
#define RF_TEXT_H

#include <SDL.h>

/* Platform text baker: shapes valid UTF-8 with system fallback and returns a
 * white, alpha-masked texture. The caller owns it. Render thread only. */
SDL_Texture *rf_text_bake(SDL_Renderer *renderer, const char *text,
                          int size, int width, int lines, int bold);

#endif
