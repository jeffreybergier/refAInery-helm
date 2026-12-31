#include "noc_worker.h"
#include "noc_platform.h"
#include "noc_assets.h"
#include "noc_outbox.h"
#include <SDL.h>
#include <stdlib.h>

#include <assert.h>
#include <stdio.h>
#include <string.h>

static int64_t photo_result(RFNocWorker *worker, const RFAsset *photo, int part, int thumbnail)
{
  assert(rf_noc_worker_media_request(worker,photo->room,photo->event,part));
  unsigned char *rgba=NULL;
  int w=0,h=0,received=0;
  int64_t source=0;
  RFPhotoTiming timing={0};
  for (int i=0;i<150;++i) {
    if (rf_noc_worker_media_take(worker,NULL,NULL,&received,&rgba,&w,&h,&source,&timing)) break;
    SDL_Delay(50);
  }
  int side=part==RF_PHOTO_FULL ? 1024 : 384;
  assert(rgba && source && received==part && w==side && h==side);
  assert(timing.cached && timing.thumbnail==thumbnail);
  assert(abs(rgba[0]-80)<=2 && abs(rgba[1]-120)<=2 && abs(rgba[2]-160)<=2 && rgba[3]==255);
  free(rgba);
  return source;
}

/* The worker artwork fetch path must keep the event id when the &part=
 * suffix is appended: a stale cursor once overwrote the encoded event and
 * every emoji fetch came back 400 from NOC. */
static void fixture(const char *prefs)
{
  assert(SDL_Init(SDL_INIT_TIMER | SDL_INIT_EVENTS) == 0);
  RFNocWorker *worker = NULL;
  char path[4096];
  RFStore db;
  RFNocProfile account = {0};
  assert(rf_noc_profile_load(&account, prefs) == 1);
  assert(rf_noc_profile_check(&account, account.ca) == 200);
  account.pat[4] = account.pat[4] == 'a' ? 'b' : 'a';
  assert(rf_noc_profile_check(&account, account.ca) == 401);
  rf_noc_profile_clear(&account);
  assert(rf_noc_worker_config(&worker, prefs, path, sizeof path) == 1);
  assert(rf_store_open(&db, path) == SQLITE_OK && rf_noc_outbox_init(&db));
  assert(rf_noc_status(worker).mess.state == RF_CONNECTING);
  assert(rf_noc_worker_start(worker));
  RFAsset owned = { .room = "!helm-line:fixture.test", .event = "pack:emoji-helmtest/emoji_grin" };
  const char *auto_packs = getenv("HELM_FIXTURE_AUTO_PACKS");
  int auto_scope = auto_packs && !strcmp(auto_packs, "1");
  if (auto_scope) {
    memcpy(owned.room, "line-", 5);
    memset(owned.room + 5, 'a', 64);
    owned.room[69] = 0;
  }
  RFAsset sticker = owned;
  snprintf(sticker.event, sizeof sticker.event, "pack:sticker-42/sticker_heart");
  RFAsset received = { .room = "!helm:fixture.test", .event = "$helm-multi", .part = 1 };
  RFAsset line = { .room = "!helm-line:fixture.test", .event = "$helm-photo", .part = -1 };
  RFAsset apple = { .room = "!helm-imessage:fixture.test", .event = "$helm-photo", .part = -1 };
  int complete = 0;
  size_t n = 0;
  for (int i = 0; i < 150 && !complete; ++i) {
    SDL_Delay(100);
    char *a = rf_asset_read(&db, &owned, 1, &n);
    char *b = rf_asset_read(&db, &received, 1, &n);
    char *c = auto_scope ? rf_asset_read(&db, &sticker, 1, &n) : NULL;
    char *d = rf_asset_read(&db, &line, 1, &n);
    char *e = rf_asset_read(&db, &apple, 1, &n);
    complete = a && b && (!auto_scope || c) && d && e;
    free(a); free(b); free(c); free(d); free(e);
  }
  const char *session = "1111111111111111111111111111111111111111111111111111111111111111";
  RFSyncStatus status=rf_noc_status(worker);
  assert(status.floor.state==RF_CURRENT && status.mess.state==RF_CURRENT);
  assert(status.floor.success && status.mess.success);
  rf_noc_refresh(worker);
  for (int i=0; i<150 && rf_noc_status(worker).refreshing; ++i) SDL_Delay(100);
  assert(!rf_noc_status(worker).refreshing);
  status = rf_noc_status(worker);
  assert(status.chat.photos.cached == 2 && !status.chat.photos.pending && status.chat.packs.cached > 0);
  int64_t source=photo_result(worker,&line,-1,1);
  assert(photo_result(worker,&line,RF_PHOTO_FULL,0)==source);
  assert(photo_result(worker,&line,-1,1)==source);
  /* Corrupt one thumbnail, not the parent. Fall back locally and rebuild
   * in the idle worker without changing the grant or downloading again. */
  assert(!sqlite3_exec(db.db,"UPDATE noc_thumbnails SET body=zeroblob(length(body)) "
    "WHERE content=(SELECT content FROM noc_assets WHERE room='!helm-line:fixture.test' AND part=-1 LIMIT 1)",NULL,NULL,NULL));
  assert(photo_result(worker,&line,-1,0)==source);
  int64_t ticket=0;
  char *preview=NULL;
  for (int i=0;i<100 && !preview;++i) {
    SDL_Delay(50);
    preview=rf_thumbnail_read(&db,&line,source,0,&n,&ticket);
  }
  assert(preview && n>2 && (unsigned char)preview[0]==0xff);
  free(preview);
  assert(photo_result(worker,&line,-1,1)==source);
  assert(rf_noc_worker_action(worker, "statistics", session, NULL));
  char outcome[96] = "";
  RFNocReport report = {0};
  for (int i = 0; i < 150 && !rf_noc_worker_outcome(worker, outcome, sizeof outcome, &report); ++i)
    SDL_Delay(100);
  assert(!strcmp(outcome, "STATISTICS UPDATED") && !strcmp(report.session, session));
  assert(report.count && report.stats.scope[0].records == 42);
  rf_noc_worker_close(worker);
  assert(complete);
  rf_store_close(&db);
  assert(rf_store_open(&db, path) == SQLITE_OK);
  assert(rf_asset_kind(&db, &line) == RF_RECENT_PHOTO && rf_asset_kind(&db, &apple) == RF_RECENT_PHOTO);
  char *photo = rf_asset_read(&db, &line, 2, &n);
  assert(photo && n > 8 && !memcmp(photo, "\x89PNG", 4));
  free(photo);
  assert(rf_assets_clear(&db) && !rf_asset_read(&db, &line, 2, &n));
  assert(!rf_asset_read(&db, &received, 2, &n));
  char *bytes = rf_asset_read(&db, &owned, 2, &n);
  assert(bytes && n > 8 && !memcmp(bytes, "\x89PNG", 4));
  free(bytes);
  if (auto_scope) {
    bytes = rf_asset_read(&db, &sticker, 2, &n);
    assert(bytes && n > 8 && !memcmp(bytes, "\x89PNG", 4));
    free(bytes);
  }
  rf_store_close(&db);
  SDL_Quit();
  puts("Unselected worker prefetched artwork; owned pack survived reopen and clear");
}

// @relation(RF-SWT-HELM-008, scope=line, role=Test)
static void sync_status(void)
{
  RFSyncStatus s = {0};
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  s.floor.state=s.mess.state=RF_CURRENT;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  s.mail.state=RF_CURRENT;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY); /* first REC page still pending */
  s.rec_absent=1;
  assert(rf_sync_level(&s)==RF_SYNC_OK);
  s.chat.photos.pending=1;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  s.chat.photos.pending=0;
  s.rec_absent=0; s.rec.state=RF_CURRENT;
  s.queued=2;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  s.queued=0; s.rec_hydrating=1;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  s.rec_hydrating=0; s.bunk_eligible=1;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  s.bunk.state=RF_STALE;
  assert(rf_sync_level(&s)==RF_SYNC_WARN);
  s.bunk.state=RF_CURRENT;
  assert(rf_sync_level(&s)==RF_SYNC_OK);
  s.backfilling=1;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  s.backfilling=0; s.hydrating=1;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  s.hydrating=0; s.selected=1;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  s.history.state=RF_CURRENT;
  assert(rf_sync_level(&s)==RF_SYNC_OK);
  s.refreshing=1;
  assert(rf_sync_level(&s)==RF_SYNC_BUSY);
  /* Active refresh must never mask any of the following failures. */
  s.history.state=RF_STALE;
  assert(rf_sync_level(&s)==RF_SYNC_WARN);
  s.selected=0;
  s.unknown=1;
  assert(rf_sync_level(&s)==RF_SYNC_WARN);
  s.unknown=0; s.failed=1;
  assert(rf_sync_level(&s)==RF_SYNC_WARN);
  s.failed=0; s.mail.state=RF_STALE;
  assert(rf_sync_level(&s)==RF_SYNC_WARN);
  s.mail.state=RF_CURRENT; s.rec.state=RF_STALE;
  assert(rf_sync_level(&s)==RF_SYNC_WARN);
  s.rec.state=RF_CURRENT; s.floor.state=RF_OFFLINE;
  assert(rf_sync_level(&s)==RF_SYNC_WARN);
  s.mess.state=RF_UNAUTHORIZED;
  assert(rf_sync_level(&s)==RF_SYNC_STOP);
  s.floor.state=s.mess.state=RF_CURRENT; s.stopped=1;
  assert(rf_sync_level(&s)==RF_SYNC_STOP);
}

int main(int argc, char **argv)
{
  RFNocProfile profile = {0};
  char token[69] = "rfn_";
  memset(token + 4, 'a', 64);
  assert(rf_noc_profile_set(&profile, "https://example.org:8443/", token));
  assert(!strcmp(profile.origin, "https://example.org:8443"));
  assert(!strcmp(profile.pat, token));
  assert(!rf_noc_profile_set(&profile, "https://example.org/path", token));
  assert(!rf_noc_profile_set(&profile, "http://example.org", token));
  assert(!rf_noc_profile_set(&profile, "https://example.org", token + 1));
  token[67] = 'G';
  assert(!rf_noc_profile_set(&profile, "https://example.org", token));
  rf_noc_profile_clear(&profile);
  sync_status();
  if (argc == 2) fixture(argv[1]);
  char path[1600];

  assert(rf_media_request_path(path, sizeof path, "!helm:fixture.test",
                               "$helm-multi", 1) > 0);
  assert(!strcmp(path, "/api/mess/media?id=%21helm%3Afixture.test"
                          "&event=%24helm-multi&part=1&rendition=helm-v1"));

  /* A standalone attachment (part < 0) carries no part index. */
  assert(rf_media_request_path(path, sizeof path, "!helm:fixture.test",
                               "$helm-denied", -1) > 0);
  assert(!strcmp(path, "/api/mess/media?id=%21helm%3Afixture.test"
                          "&event=%24helm-denied&rendition=helm-v1"));

  /* Part 0 is a valid index and must survive the append. */
  assert(rf_media_request_path(path, sizeof path, "t", "$e", 0) > 0);
  assert(!strcmp(path, "/api/mess/media?id=t&event=%24e&part=0&rendition=helm-v1"));

  /* Reserved characters in the event are percent-encoded, not passed raw. */
  assert(rf_media_request_path(path, sizeof path, "t", "$a b/c", 3) > 0);
  assert(!strcmp(path, "/api/mess/media?id=t&event=%24a%20b%2Fc&part=3&rendition=helm-v1"));

  /* Truncated output reports failure and stays NUL-terminated. */
  assert(rf_media_request_path(path, 12, "!helm:fixture.test", "$helm-multi",
                               1) == 0);
  assert(strlen(path) <= 11);
  assert(rf_media_request_path(path, 40, "!helm:fixture.test", "$helm-multi",
                               1) == 0);
  assert(strlen(path) <= 39);

  const char *article="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  const char *image="rec:cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc:bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
  assert(rf_media_request_path(path,sizeof path,article,image,-1)>0);
  assert(!strncmp(path,"/api/rec/media?id=",18) && strstr(path,"&asset=bbbb") && strstr(path,"&ref=cccc"));
  assert(!rf_media_request_path(path,sizeof path,"bad",image,-1));
  /* LINE pack previews ride the same entry point under the "pack:" event
   * prefix: the path targets the pack-media route with room, pack and asset
   * all encoded, and the part index is irrelevant (never appended). */
  assert(rf_media_request_path(path, sizeof path, "!helm:fixture.test",
                               "pack:sticker-42/sticker_heart", 0) > 0);
  assert(!strcmp(path, "/api/mess/line-packs/media?id=%21helm%3Afixture.test"
                          "&pack=sticker-42&asset=sticker_heart&rendition=helm-v1"));
  assert(rf_media_request_path(path, sizeof path, "t", "pack:emoji-1/a", -1) > 0);
  assert(!strcmp(path, "/api/mess/line-packs/media?id=t&pack=emoji-1&asset=a&rendition=helm-v1"));
  /* Reserved characters in pack and asset ids are percent-encoded. */
  assert(rf_media_request_path(path, sizeof path, "t", "pack:p/x y", 0) > 0);
  assert(!strcmp(path, "/api/mess/line-packs/media?id=t&pack=p&asset=x%20y&rendition=helm-v1"));
  /* Malformed pack events fail like truncation and never reach the wire. */
  assert(rf_media_request_path(path, sizeof path, "t", "pack:", 0) == 0);
  assert(rf_media_request_path(path, sizeof path, "t", "pack:/a", 0) == 0);
  assert(rf_media_request_path(path, sizeof path, "t", "pack:p/", 0) == 0);
  assert(rf_media_request_path(path, sizeof path, "t", "pack:p", 0) == 0);
  /* Truncated pack output reports failure and stays NUL-terminated. */
  assert(rf_media_request_path(path, 24, "t", "pack:p/a", 0) == 0);
  assert(strlen(path) <= 23);

  puts("noc-worker-test ok");
  return 0;
}