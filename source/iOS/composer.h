#ifndef RF_IOS_COMPOSER_H
#define RF_IOS_COMPOSER_H

#include <SDL.h>

/* One active editor per SDL window. Context is borrowed until close. */
void rf_ios_view_points(SDL_Window *window, int *width, int *height);
int rf_ios_editor_show(SDL_Window *window, void *context, SDL_Rect box,
                       int width, int height, SDL_Color ink, const char *draft,
                       int search);
void rf_ios_editor_close(void);
int rf_ios_edit(void *context, const char *text, size_t bytes, int marked);
void rf_ios_keyboard(void *context, double fraction, double editor);

#endif
