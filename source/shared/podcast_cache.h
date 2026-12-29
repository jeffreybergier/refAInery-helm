#ifndef RF_PODCAST_CACHE_H
#define RF_PODCAST_CACHE_H
#include "media_adapter.h"
#include "store.h"

/* UI-side SQLite mailbox and current copy lookup; no disk or HTTP on this
 * thread. A play request reserves the single playback pin until released. */
#if defined(RF_HELM_MEDIA)
int rf_podcast_request(RFStore *db,const char *id,int play);
/* 1: playable, 0: missing/loading, -1: failed. Pin before handing a copy to
 * the player and clear the pin after unload (including on failure). */
int rf_podcast_copy(RFStore *db,const char *id,RFMediaCopy *out);
void rf_podcast_pin(RFStore *db,const char *id);
/* Local settings: allow_other (0/1); persist (1 requests persistence). */
int rf_podcast_setting(RFStore *db,const char *key,int value);
#endif
#endif
