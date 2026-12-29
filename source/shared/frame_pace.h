#ifndef HELM_FRAME_PACE_H
#define HELM_FRAME_PACE_H

#include <SDL.h>

/* SDL 2.0.3 polls every 10 ms even when the finite timeout is shorter.
 * Keep its pump cadence, but never deliberately sleep past the deadline. */
static inline int rf_legacy_wait(SDL_Event *event, Uint32 started, Uint32 timeout)
{
  for (;;) {
    if (SDL_PollEvent(event)) return 1;
    Uint32 elapsed = SDL_GetTicks() - started;
    if (elapsed >= timeout) return 0;
    SDL_Delay(SDL_min(timeout - elapsed, 10u));
  }
}

#endif
