/* Standalone main-run-loop test; link media_adapter + its production fork. */
#import <UIKit/UIKit.h>
#import <MediaPlayer/MediaPlayer.h>
#include <assert.h>
#include <string.h>
#include <sys/stat.h>
#include "media_platform.h"

static const char *fixture, *podcastFixture;
static NSData *podcastBytes;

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
  if (podcastFixture && !strcmp(copy->item.scope, "podcast")) {
    if (!strcmp(copy->representation.scope, "podcast-stream")) lease->memory = [podcastBytes bytes];
    else lease->path = podcastFixture;
    return RF_MEDIA_OK;
  }
  if (fixture && !strcmp(copy->item.id, "fixture")) {
    lease->path = fixture; /* test runner retains it until exit */
    return RF_MEDIA_OK;
  }
  return RF_MEDIA_MISSING;
}

static void release_lease(RFIOSMediaLease *lease)
{
  if (lease->memory) assert(lease->memory == [podcastBytes bytes]);
  else assert(lease->path && (lease->path == fixture || lease->path == podcastFixture ||
                             !strncmp(lease->path, "https://", 8)));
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

// @relation(RF-SWT-HELM-POD-001, scope=range_start, role=Test)
static void check_podcast_mp3(RFMediaPlayer *player, struct Events *events, const char *path,
                              BOOL memory)
{
  /* Real 25 s CBR MP3 from the podcast journey (Bridge Report), including
   * encoder padding. No RSS duration reaches either decode path. */
  struct stat state;
  podcastFixture = path;
  assert(path[0] == '/' && stat(path, &state) == 0 && state.st_size > 0);
  RFMediaCopy mp3 = { .item = {"podcast", "bridge"}, .representation = {"podcast", "audio"},
    .revision = "revision-1", .mime = "audio/mpeg", .bytes = (uint64_t)state.st_size };
  if (memory) {
    strcpy(mp3.representation.scope, "podcast-stream");
    podcastBytes = [[NSData alloc] initWithContentsOfFile:[NSString stringWithUTF8String:path]];
    assert([podcastBytes length] == mp3.bytes);
  }
  assert(rf_media_player_load(player, 7, &mp3, 22000) == RF_MEDIA_OK);
  until(events, RF_MEDIA_READY, 7, 0);
  assert(events->last.duration_ms >= 24900 && events->last.duration_ms <= 25100);
  /* AVAudioPlayer may report the containing 36 ms MP3 packet. It must
   * not clamp the 22 s resume to the former ~20 s estimate. */
  assert(events->last.position_ms >= 21964 && events->last.position_ms <= 22036);
  int64_t duration = events->last.duration_ms;
  RFMediaCommand seek = {.kind = RF_MEDIA_SEEK, .position_ms = 23024};
  assert(rf_media_player_control(player, 7, 1, &seek) == RF_MEDIA_OK);
  until(events, RF_MEDIA_POSITION, 7, 1);
  assert(events->last.position_ms >= 22988 && events->last.position_ms <= 23060);
  seek.position_ms = duration;
  assert(rf_media_player_control(player, 7, 2, &seek) == RF_MEDIA_OK);
  until(events, RF_MEDIA_POSITION, 7, 2);
  assert(events->last.position_ms == seek.position_ms);
  assert(events->byKind[RF_MEDIA_ENDED].load_id != 7);
  rf_media_player_unload(player, 7);
}
// @relation(RF-SWT-HELM-POD-001, scope=range_end)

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
  /* A guest shell does not own SpringBoard's Now Playing metadata. */
  if (argc == 3 && (!strcmp(argv[1], "--mp3") || !strcmp(argv[1], "--mp3-memory"))) {
    check_podcast_mp3(player, &events, argv[2], !strcmp(argv[1], "--mp3-memory"));
    rf_media_player_close(player);
    assert(rf_ios_media_mount(NULL, NULL, NULL, NULL) == RF_MEDIA_OK);
    [view release];
    [pool drain];
    [podcastBytes release];
    return 0;
  }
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

  if (argc >= 2) {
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

  // @relation(RF-SWT-HELM-POD-001, scope=range_start, role=Test)
  if (argc == 3) {
    BOOL modern = [NSClassFromString(@"AVAssetResourceLoadingRequest")
        instancesRespondToSelector:NSSelectorFromString(@"contentInformationRequest")];
    podcastFixture = argv[2]; /* absolute, synthetic WAV >= 1 second */
    podcastBytes = [[NSData alloc] initWithContentsOfFile:[NSString stringWithUTF8String:podcastFixture]];
    assert(podcastFixture[0] == '/' && [podcastBytes length] > 44);
    RFMediaCopy pod = { .item = {"podcast", "episode"}, .representation = {"podcast", "audio"},
      .revision = "revision-1", .mime = "audio/wav", .bytes = [podcastBytes length] };
    for (uint64_t id = 5; id < 7; ++id) {
      if (id == 6) strcpy(pod.representation.scope, "podcast-stream");
      assert(rf_media_player_load(player, id, &pod, 100) == RF_MEDIA_OK);
      until(&events, RF_MEDIA_READY, id, 0);
      int64_t duration = events.last.duration_ms;
      assert(duration >= 1000 && events.last.position_ms == 100);
      assert(events.byKind[RF_MEDIA_STARTED].load_id != id);
      RFMediaCommand command = {.kind = RF_MEDIA_PLAY};
      assert(rf_media_player_control(player, id, 1, &command) == RF_MEDIA_OK);
      assert(events.byKind[RF_MEDIA_STARTED].load_id != id);
      until(&events, RF_MEDIA_STARTED, id, 1);
      assert(events.last.rate == 1 && events.last.position_ms == 100);
      command.kind = RF_MEDIA_PAUSE;
      assert(rf_media_player_control(player, id, 2, &command) == RF_MEDIA_OK);
      until(&events, RF_MEDIA_PAUSED, id, 2);
      BOOL legacyMemory = !modern && id == 6;
      if (modern || legacyMemory) {
        command = (RFMediaCommand){.kind = RF_MEDIA_RATE, .rate = 0.5};
        assert(rf_media_player_control(player, id, 3, &command) == RF_MEDIA_OK);
        until(&events, RF_MEDIA_POSITION, id, 3);
        assert(events.last.rate == 0.5);
      }
      command = (RFMediaCommand){.kind = RF_MEDIA_SEEK, .position_ms = duration};
      assert(rf_media_player_control(player, id, 4, &command) == RF_MEDIA_OK);
      until(&events, RF_MEDIA_POSITION, id, 4);
      assert(events.byKind[RF_MEDIA_ENDED].load_id != id);
      command.position_ms = duration - 500;
      assert(rf_media_player_control(player, id, 5, &command) == RF_MEDIA_OK);
      until(&events, RF_MEDIA_POSITION, id, 5);
      assert(events.byKind[RF_MEDIA_ENDED].load_id != id);
      command = (RFMediaCommand){.kind = RF_MEDIA_RATE, .rate = modern || legacyMemory ? 3 : 1};
      if (legacyMemory) {
        assert(rf_media_player_control(player, id, 6, &command) == RF_MEDIA_UNSUPPORTED);
        command.rate = 2;
      }
      assert(rf_media_player_control(player, id, 7, &command) == RF_MEDIA_OK);
      until(&events, RF_MEDIA_POSITION, id, 7);
      assert(events.last.rate == command.rate);
      rf_media_player_foreground(player, 0);
      command.kind = RF_MEDIA_PLAY;
      assert(rf_media_player_control(player, id, 8, &command) == RF_MEDIA_OK);
      until(&events, RF_MEDIA_STARTED, id, 8);
      until(&events, RF_MEDIA_ENDED, id, 0);
      assert(events.last.position_ms >= duration - 1);
      rf_media_player_unload(player, id);
      rf_media_player_foreground(player, 1);
    }
  }
  // @relation(RF-SWT-HELM-POD-001, scope=range_end)

  int final_count = events.count;
  assert(rf_media_player_load(player, 8, &copy, 0) == RF_MEDIA_OK);
  rf_media_player_close(player);
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.25]];
  assert(events.count == final_count);
  assert(rf_ios_media_mount(NULL, NULL, NULL, NULL) == RF_MEDIA_OK);
  [view release];
  [pool drain];
  [podcastBytes release];
  return 0;
}
