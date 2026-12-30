#ifndef RF_IOS_WINDOW_H
#define RF_IOS_WINDOW_H

#include "theme.h"

/* Main thread only. Pass NULL before destroying the SDL renderer. */
void rf_ios_window_theme(SDL_Window *window, const RFTheme *theme);
/* Main thread only. Returns nonzero when the SDL layout needs a refit. */
int rf_ios_window_player(SDL_Window *window, int presented);
/* Returns the top overlap in points, zero for an already inset host. */
int rf_ios_view_points(SDL_Window *window, int *width, int *height);

#ifdef __OBJC__
@class UIView;
/* Borrowed SDL content view, also used by the native editors. */
UIView *rf_ios_host_view(SDL_Window *window);
#endif

#endif
