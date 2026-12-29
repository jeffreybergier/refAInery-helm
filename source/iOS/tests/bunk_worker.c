/* CLI probe: UIKit does not run SDL_main for this executable. */
#define SDL_MAIN_HANDLED
#include <SDL.h>

__attribute__((constructor)) static void ready(void)
{
  SDL_SetMainReady();
}

#include "../../tests/bunk_sync_test.c"
