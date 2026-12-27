#ifndef RF_IOS_ACCOUNT_H
#define RF_IOS_ACCOUNT_H
#include "theme.h"

/* Called on the UIKit thread before opening a cache or starting a worker. */
int rf_ios_account(SDL_Window *window, const RFTheme *editing);
#endif
