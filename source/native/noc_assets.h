#ifndef RF_NOC_ASSETS_H
#define RF_NOC_ASSETS_H
#include "store.h"

#define RF_VISUAL_BYTES (512LL * 1024 * 1024)
#define RF_ORIGINAL_BYTES (2LL * 1024 * 1024 * 1024)
enum { RF_VISUAL, RF_ORIGINAL, RF_OWNED, RF_CATALOG, RF_PACK, RF_RECENT_PHOTO };
typedef struct {
  char room[RF_ID_SIZE], event[512];
  int part, kind, check_cached;
} RFAsset;

/* Worker only. Schedule inside the enclosing projection transaction. */
/* One display recipe per current source role; NULL prepared body aliases
 * an already suitable original. Never publish by reusable blob ID alone. */
enum { RF_VARIANT_LIST=1, RF_VARIANT_VIDEO, RF_VARIANT_CHAT, RF_VARIANT_DOCUMENT };
int rf_variant_finish(RFStore *db,int64_t ticket,const void *bytes,size_t size);
int rf_variant_seed(RFStore *db);
int rf_variant_next(RFStore *db,RFAsset *key);
char *rf_variant_read(RFStore *db,const RFAsset *key,int64_t now,size_t *size,
                      int64_t *ticket,int *role,int *prepared);
void rf_variant_retry(RFStore *db,int64_t ticket,int broken);
int rf_assets_upgrade(RFStore *db); /* SQLite result, including migration errors */
static inline int rf_assets_init(RFStore *db) { return rf_assets_upgrade(db) == SQLITE_OK; }
int rf_asset_schedule(RFStore *db, const char *room, const char *event, int part, int kind);
/* Message timestamps may be seconds or milliseconds. Worker clocks use seconds. */
int rf_asset_schedule_photo(RFStore *db, const char *room, const char *event, int64_t stamp, int64_t now);
int rf_assets_age_photos(RFStore *db, int64_t now, int64_t historical_limit);
int rf_asset_next(RFStore *db, int64_t now, RFAsset *out);
/* REC artwork shares the visual budget, but only the media worker may
 * dispatch it. The empty room and reserved part cannot name a chat part. */
#define RF_ART_PART (-4)
#define RF_ART_STAGE "temp.rec_art_stage"
typedef struct { int cached, pending, deferred, unavailable; } RFArtworkCounts;
typedef struct { RFArtworkCounts photos, received, packs; } RFChatAssetCounts;
int rf_chat_counts(RFStore *db, int64_t now, RFChatAssetCounts *counts);
int rf_art_publish(sqlite3 *db); /* inside the catalog transaction */
int rf_art_next(RFStore *db, int64_t now, RFAsset *out);
int rf_art_due(RFStore *db, const RFAsset *key, int64_t *due);
int rf_art_counts(RFStore *db, RFArtworkCounts *counts);
int rf_asset_kind(RFStore *db, const RFAsset *key);
int rf_asset_share(RFStore *db, const RFAsset *key);
int rf_asset_defer(RFStore *db, const RFAsset *key, int64_t until);
/* Non-HTTP issues. A transport failure is 0. */
enum { RF_IMAGE_WRITE = -1, RF_IMAGE_DECODE = -2 };
int rf_asset_fail(RFStore *db, const RFAsset *key, int64_t now, int issue);
/* Caller owns the returned compressed bytes. now=0 checks without touching LRU. */
char *rf_asset_read(RFStore *db, const RFAsset *key, int64_t now, size_t *size);
int rf_asset_save(RFStore *db, const RFAsset *key, const char *bytes, size_t size,
                  int64_t now, int64_t limit);
int rf_assets_clear(RFStore *db);

/* Standalone MESS artwork authority. A generation survives ordinary byte
 * eviction, but deleting the asset retires it permanently. Only the worker
 * acquires a generation; the UI checks it on publication/refresh. */
int64_t rf_asset_photo_acquire(RFStore *db, const RFAsset *key);
int rf_asset_photo_save(RFStore *db, const RFAsset *key, const char *bytes, size_t size,
                        int64_t now, int64_t limit, int64_t source);
/* Prepared bytes are optional; a non-NULL zero-length thumbnail means the
 * original already fits. Both lengths are charged to the same LRU row. */
int rf_asset_photo_prepared(RFStore *db, const RFAsset *key, const char *bytes, size_t size,
                            int64_t now, int64_t limit, int64_t source,
                            const unsigned char *thumbnail, size_t length);
/* Caller owns returned bytes. A ticket belongs to one immutable payload,
 * unlike the authorization generation which survives byte replacement. */
char *rf_thumbnail_read(RFStore *db, const RFAsset *key, int64_t source, int64_t now,
                        size_t *size, int64_t *ticket);
char *rf_thumbnail_next(RFStore *db, int64_t *ticket, size_t *size);
int rf_thumbnail_finish(RFStore *db, int64_t ticket, const void *bytes,
                        size_t size, int64_t historical_limit);
void rf_thumbnail_repair(RFStore *db, int64_t ticket);
int64_t rf_thumbnail_pending(RFStore *db,int64_t source);
int rf_asset_photo_allowed(RFStore *db, const char *room, const char *event);
uint64_t rf_asset_photos_live(RFStore *db, const int64_t *sources, size_t count);
#endif
