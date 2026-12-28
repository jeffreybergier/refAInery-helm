/* Standalone main-run-loop test; link media_adapter + its production fork. */
#import <UIKit/UIKit.h>
#import <MediaPlayer/MediaPlayer.h>
#include <assert.h>
#include <string.h>
#include <sys/stat.h>
#include "media_platform.h"

static const char *fixture;

static RFMediaResult acquire(const char *profile, const RFMediaCopy *copy,
                             RFIOSMediaLease *lease)
{
  assert(![NSThread isMainThread]);
  assert(strcmp(profile, "fixture-profile") == 0);
  assert(strcmp(copy->revision, "revision-1") == 0);
  if (!strcmp(copy->item.id, "not-local")) {
    lease->path = "https://example.invalid/never-fetched.mp4";
    return RF_MEDIA_OK; /* exercise defense against a broken storage bridge */
  }
  if (fixture && !strcmp(copy->item.id, "fixture")) {
    lease->path = fixture; /* test runner retains it until exit */
    return RF_MEDIA_OK;
  }
  return RF_MEDIA_MISSING;
}

static void release_lease(RFIOSMediaLease *lease)
{
  assert(lease->path && (lease->path == fixture || !strncmp(lease->path, "https://", 8)));
}

struct Events { int count; RFMediaPlayerEvent last, byKind[RF_MEDIA_REMOTE + 1]; };
static void event(void *context, const RFMediaPlayerEvent *value)
{
  struct Events *events = context;
  assert([NSThread isMainThread]);
  ++events->count;
  events->last = *value;
  events->byKind[value->kind] = *value;
}

static void until(struct Events *events, RFMediaEventKind kind, uint64_t load, uint64_t serial)
{
  NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  while (events->byKind[kind].load_id != load || events->byKind[kind].serial != serial) {
    assert(events->byKind[RF_MEDIA_FAILED].load_id != load || kind == RF_MEDIA_FAILED);
    assert([deadline timeIntervalSinceNow] > 0);
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
  }
}

int main(int argc, const char *argv[])
{
  NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
  UIView *view = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, 480)];
  RFIOSMediaFiles files = { acquire, release_lease };
  struct Events events = {0};
  RFMediaPlayer *player = NULL;
  RFMediaCopy copy = { .item = {"rec", "video"}, .representation = {"rec", "file"},
                       .revision = "revision-1", .mime = "video/mp4", .bytes = 42 };

  // @relation(RF-SWT-MEDIA-HELM-014, scope=range_start, role=Test)
  assert(rf_media_player_open(&player, event, &events) != RF_MEDIA_OK);
  assert(rf_ios_media_mount_view(view, NULL, "fixture-profile", &files) == RF_MEDIA_OK);
  assert(rf_media_player_open(&player, event, &events) == RF_MEDIA_OK);
  assert(rf_media_player_load(player, 1, &copy, 0) == RF_MEDIA_OK);
  assert(events.count == 0);

  // @relation(RF-SWT-MEDIA-HELM-025, scope=range_start, role=Test)
  RFMediaNow now = {.load_id=1,.label={.artwork={"rec","rca_fixture"},.title="Fixture"},.rate=1};
  rf_media_player_now(player,&now);
  MPNowPlayingInfoCenter *center=[MPNowPlayingInfoCenter defaultCenter];
  assert(![[center nowPlayingInfo] objectForKey:MPMediaItemPropertyArtwork]);
  const unsigned char pixel[]={30,60,90,255};
  rf_media_platform_artwork(0,&now.label.artwork,pixel,1,1);
  assert([[center nowPlayingInfo] objectForKey:MPMediaItemPropertyArtwork]);
  rf_media_platform_artwork(0,NULL,NULL,0,0);
  assert(![[center nowPlayingInfo] objectForKey:MPMediaItemPropertyArtwork]);
  // @relation(RF-SWT-MEDIA-HELM-025, scope=range_end)
  // @relation(RF-SWT-MEDIA-HELM-014, scope=range_end)

  // @relation(RF-SWT-MEDIA-HELM-023, scope=range_start, role=Test)
  rf_media_player_unload(player, 1);
  assert(rf_media_player_load(player, 2, &copy, 0) == RF_MEDIA_OK);
  memset(&copy, 0, sizeof(copy)); /* accepted requests own their identity */
  rf_media_player_unload(player, 1); /* stale unload cannot affect 2 */
  until(&events, RF_MEDIA_FAILED, 2, 0);
  assert(events.count == 1 && events.last.kind == RF_MEDIA_FAILED);
  assert(events.last.error == RF_MEDIA_MISSING && events.last.position_ms == -1);
  // @relation(RF-SWT-MEDIA-HELM-023, scope=range_end)

  // @relation(RF-SWT-MEDIA-HELM-014, scope=range_start, role=Test)
  copy = (RFMediaCopy){ .item = {"rec", "not-local"}, .representation = {"rec", "file"},
                       .revision = "revision-1", .mime = "video/mp4", .bytes = 42 };
  assert(rf_media_player_load(player, 3, &copy, 0) == RF_MEDIA_OK);
  until(&events, RF_MEDIA_FAILED, 3, 0);
  assert(events.last.error == RF_MEDIA_CORRUPT && !events.byKind[RF_MEDIA_READY].load_id);
  // @relation(RF-SWT-MEDIA-HELM-014, scope=range_end)

  if (argc == 2) {
    struct stat state;
    fixture = argv[1];
    assert(fixture[0] == '/' && stat(fixture, &state) == 0 && state.st_size > 0);
    strcpy(copy.item.id, "fixture");
    copy.bytes = (uint64_t)state.st_size;
    assert(rf_media_player_load(player, 4, &copy, 0) == RF_MEDIA_OK);
    until(&events, RF_MEDIA_READY, 4, 0);
    assert(events.byKind[RF_MEDIA_READY].position_ms == 0);
    assert(!events.byKind[RF_MEDIA_STARTED].load_id); /* preparation never plays */

    // @relation(RF-SWT-MEDIA-HELM-016, scope=range_start, role=Test)
    RFMediaCommand command = { .kind = RF_MEDIA_START };
    assert(rf_media_player_control(player, 4, 1, &command) == RF_MEDIA_INVALID);
    command.kind = RF_MEDIA_PLAY;
    assert(rf_media_player_control(player, 3, 1, &command) == RF_MEDIA_STALE);
    assert(rf_media_player_control(player, 4, 1, &command) == RF_MEDIA_OK);
    assert(!events.byKind[RF_MEDIA_STARTED].load_id);
    until(&events, RF_MEDIA_STARTED, 4, 1);
    assert(events.byKind[RF_MEDIA_STARTED].position_ms == 0);
    command.kind = RF_MEDIA_PAUSE;
    assert(rf_media_player_control(player, 4, 2, &command) == RF_MEDIA_OK);
    until(&events, RF_MEDIA_PAUSED, 4, 2);
    command = (RFMediaCommand){ .kind = RF_MEDIA_SEEK, .position_ms = 1000 };
    assert(rf_media_player_control(player, 4, 3, &command) == RF_MEDIA_OK);
    until(&events, RF_MEDIA_POSITION, 4, 3);
    assert(events.last.position_ms == 1000);
    // @relation(RF-SWT-MEDIA-HELM-016, scope=range_end)

    // @relation(RF-SWT-MEDIA-HELM-018, scope=range_start, role=Test)
    command = (RFMediaCommand){ .kind = RF_MEDIA_AUDIO_ONLY, .enabled = 1 };
    assert(rf_media_player_control(player, 4, 4, &command) == RF_MEDIA_OK);
    command.enabled = 0;
    assert(rf_media_player_control(player, 4, 5, &command) == RF_MEDIA_OK);
    command = (RFMediaCommand){ .kind = RF_MEDIA_RATE, .rate = 1 };
    assert(rf_media_player_control(player, 4, 6, &command) == RF_MEDIA_OK);
    command.kind = RF_MEDIA_PLAY;
    assert(rf_media_player_control(player, 4, 7, &command) == RF_MEDIA_OK);
    until(&events, RF_MEDIA_STARTED, 4, 7);
    assert(events.byKind[RF_MEDIA_STARTED].position_ms == 1000);
    // @relation(RF-SWT-MEDIA-HELM-018, scope=range_end)

    // @relation(RF-SWT-MEDIA-HELM-023, scope=range_start, role=Test)
    int64_t duration = events.byKind[RF_MEDIA_READY].duration_ms;
    assert(duration >= 3000);
    command = (RFMediaCommand){ .kind = RF_MEDIA_SEEK, .position_ms = duration - 1000 };
    assert(rf_media_player_control(player, 4, 8, &command) == RF_MEDIA_OK);
    until(&events, RF_MEDIA_POSITION, 4, 8);
    until(&events, RF_MEDIA_ENDED, 4, 0);
    assert(events.last.position_ms >= duration - 1000);
    // @relation(RF-SWT-MEDIA-HELM-023, scope=range_end)
  }

  int final_count = events.count;
  assert(rf_media_player_load(player, 5, &copy, 0) == RF_MEDIA_OK);
  rf_media_player_close(player);
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.25]];
  assert(events.count == final_count);
  assert(rf_ios_media_mount(NULL, NULL, NULL, NULL) == RF_MEDIA_OK);
  [view release];
  [pool drain];
  return 0;
}
