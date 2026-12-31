#ifndef RF_IOS_COMPOSER_H
#define RF_IOS_COMPOSER_H

#include <SDL.h>

/* One active editor per SDL window. Context is borrowed until close. */
int rf_ios_editor_show(SDL_Window *window, void *context, SDL_Rect box,
                       int width, int height, SDL_Color ink, const char *draft,
                       int search);
void rf_ios_editor_close(void);
/* Main thread; URL is borrowed for this call only. */
int rf_ios_copy(const char *text);
int rf_ios_open_external(const char *url);
int rf_ios_edit(void *context, const char *text, size_t bytes, int marked);
/* A nonzero return asks UIKit to supply timing samples for this transition. */
int rf_ios_keyboard(void *context, double fraction, double editor, Uint32 duration);
double rf_ios_keyboard_phase(void);

#endif
