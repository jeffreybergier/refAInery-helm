#ifndef RF_IOS_BACKGROUND_H
#define RF_IOS_BACKGROUND_H

/* Main thread only. One registration per live, connected worker session.
 * Stop before destroying the session or returning to account selection. */
void rf_ios_background_start(void);
void rf_ios_background_stop(void);

#endif
