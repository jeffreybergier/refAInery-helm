#import "media_platform.h"
#import "RDLPDownloadedPlayerViewController.h"
#import "player/RDLPPlayerVideoLayer.h"
#import <MediaPlayer/MediaPlayer.h>
#include <SDL.h>
#include <stdlib.h>
#include <string.h>
#include "media_sample.h"
#include "podcast_network.h"
#include "window.h"

static UIView *mountedHost;
static SDL_Renderer *mountedRenderer;
static NSString *mountedProfile;
static RFIOSMediaFiles mountedFiles;
static NSOperationQueue *leaseQueue;
static RFMediaPlayer *activePlayer;
static struct {
  RFMediaKey key;
  MPMediaItemArtwork *image;
} artworkSlots[RF_MEDIA_ARTWORK_SLOTS];

static BOOL valid_text(const char *text, size_t cap, BOOL required)
{
  const char *end = memchr(text, 0, cap);
  return end && (!required || end != text) &&
    [NSString stringWithUTF8String:text] != nil;
}

// @relation(RF-SW-MEDIA-HELM-000, scope=line, role=Implementation)
RFMediaResult rf_ios_media_mount_view(UIView *host, SDL_Renderer *renderer,
                                      const char *profile, const RFIOSMediaFiles *files)
{
  if (activePlayer) return RF_MEDIA_BUSY;
  NSString *name = nil;
  if (host) {
    if (!profile || !files || !files->acquire || !files->release) return RF_MEDIA_INVALID;
    size_t length = 0;
    while (length < RF_MEDIA_ID_CAP && profile[length]) ++length;
    if (!length || length == RF_MEDIA_ID_CAP) return RF_MEDIA_INVALID;
    name = [[NSString alloc] initWithUTF8String:profile];
    if (!name) return RF_MEDIA_INVALID;
  } else if (renderer || profile || files) return RF_MEDIA_INVALID;
  [host retain];
  [mountedHost release]; mountedHost = host;
  [mountedProfile release]; mountedProfile = name;
  mountedRenderer = renderer;
  mountedFiles = files ? *files : (RFIOSMediaFiles){0};
  return RF_MEDIA_OK;
}

RFMediaResult rf_ios_media_mount(SDL_Window *window, SDL_Renderer *renderer,
                                 const char *profile, const RFIOSMediaFiles *files)
{
  if (!window) return rf_ios_media_mount_view(nil, renderer, profile, files);
  UIView *host = rf_ios_host_view(window);
  if (!host || !renderer) return RF_MEDIA_INVALID;
  RFMediaResult result = rf_ios_media_mount_view(host, renderer, profile, files);
  if (result == RF_MEDIA_OK) {
    /* HELM requests RGBA. Let the AVPlayerLayer below the SDL drawable
     * show through the transparent player cutout, not the controls. */
    [host setOpaque:NO];
    [[host layer] setOpaque:NO];
  }
  return result;
}

@class RFIOSMediaBridge;
/* Typed selector dispatch: the SDK predates the position command and ARMv7
 * has no @available runtime. Every optional selector is feature-checked. */
@protocol RFMediaRemoteRuntime
+ (id)sharedCommandCenter;
- (double)positionTime;
- (void)addTarget:(id)target action:(SEL)action;
- (void)removeTarget:(id)target action:(SEL)action;
- (void)setEnabled:(BOOL)enabled;
@end

enum { RFToggle = -1 };

// @relation(RF-SW-MEDIA-HELM-025, scope=range_start, role=Implementation)
@interface RFMediaRemoteTarget : NSObject {
  RFIOSMediaBridge *bridge_; /* only read or cleared on the main thread */
  uint64_t loadID_;
  id center_;
  BOOL legacy_;
}
- (id)initWithBridge:(RFIOSMediaBridge *)bridge loadID:(uint64_t)loadID;
- (BOOL)acceptLegacyEvent:(UIEvent *)input;
- (void)update:(const RFMediaNow *)now;
- (void)invalidate;
@end

@interface RFIOSMediaBridge : NSObject {
@public
  UIView *host, *video;
  UIButton *done;
  SDL_Renderer *renderer;
  NSString *profile;
  RFIOSMediaFiles files;
  RFMediaPlayerEventFn event;
  void *context;
  RDLPDownloadedPlayerViewController *load, *reserved;
  AVPlayerLayer *layer;
  RFMediaRemoteTarget *remote;
  RFMediaSurface surface;
  RFMediaNow now;
  RFIOSMediaAudioLifetime audio;
  BOOL foreground, active, picture, podcast, audioOnly, fullscreen, fill;
}
- (void)updateSurface;
- (void)clearNow;
- (void)clearReservation;
- (void)unload;
- (void)releaseIdleAudio;
- (void)remote:(int)kind position:(int64_t)position loadID:(uint64_t)loadID;
@end

#define RF_SYSTEM_COMMANDS(X) \
  X(playCommand,           playEvent,   RF_MEDIA_PLAY,  now->can_play) \
  X(pauseCommand,          pauseEvent,  RF_MEDIA_PAUSE, now->can_pause) \
  X(togglePlayPauseCommand,toggleEvent, RFToggle,       now->can_play || now->can_pause) \
  X(stopCommand,           stopEvent,   RF_MEDIA_STOP,  YES) \
  X(previousTrackCommand,  prevEvent,   RF_MEDIA_PREV,  now->can_prev) \
  X(nextTrackCommand,      nextEvent,   RF_MEDIA_NEXT,  now->can_next) \
  X(changePlaybackPositionCommand, seekEvent, RF_MEDIA_SEEK, now->can_seek)

typedef struct { int kind; int64_t position; } RFSystemCommand;

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
@implementation RFMediaRemoteTarget
- (id)initWithBridge:(RFIOSMediaBridge *)bridge loadID:(uint64_t)loadID
{
  self = [super init];
  if (!self) return nil;
  bridge_ = bridge;
  loadID_ = loadID;
  Class center = NSClassFromString(@"MPRemoteCommandCenter");
  if ([center respondsToSelector:@selector(sharedCommandCenter)])
    center_ = [(id<RFMediaRemoteRuntime>)center sharedCommandCenter];
  if (center_) {
#define REGISTER(command, handler, kind, enabled) \
    [(id<RFMediaRemoteRuntime>)[self commandNamed:@#command] addTarget:self action:@selector(handler:)];
    RF_SYSTEM_COMMANDS(REGISTER)
#undef REGISTER
  } else {
    legacy_ = YES;
    [[UIApplication sharedApplication] beginReceivingRemoteControlEvents];
  }
  return self;
}

- (id)commandNamed:(NSString *)name
{
  SEL selector = NSSelectorFromString(name);
  if (![center_ respondsToSelector:selector]) return nil;
  IMP getter = [center_ methodForSelector:selector];
  id command = ((id (*)(id, SEL))getter)(center_, selector);
  return [command respondsToSelector:@selector(addTarget:action:)] &&
         [command respondsToSelector:@selector(removeTarget:action:)] &&
         [command respondsToSelector:@selector(setEnabled:)] ? command : nil;
}

- (void)update:(const RFMediaNow *)now
{
#define ENABLE(command, handler, kind, enabled) \
  [(id<RFMediaRemoteRuntime>)[self commandNamed:@#command] setEnabled:(enabled) != 0];
  RF_SYSTEM_COMMANDS(ENABLE)
#undef ENABLE
}

- (void)invalidate
{
  bridge_ = nil;
  if (legacy_) {
    legacy_ = NO;
    [[UIApplication sharedApplication] endReceivingRemoteControlEvents];
  }
#define REMOVE(command, handler, kind, enabled) do { \
  id<RFMediaRemoteRuntime> target = [self commandNamed:@#command]; \
  [target setEnabled:NO]; [target removeTarget:self action:@selector(handler:)]; \
} while (0);
  RF_SYSTEM_COMMANDS(REMOVE)
#undef REMOVE
  center_ = nil;
}

- (void)enqueue:(RFSystemCommand)command
{
  NSValue *value = [NSValue value:&command withObjCType:@encode(RFSystemCommand)];
  if ([NSThread isMainThread])
    [self performSelector:@selector(deliver:) withObject:value afterDelay:0
                  inModes:@[NSRunLoopCommonModes]];
  else [self performSelectorOnMainThread:@selector(deliver:) withObject:value
                           waitUntilDone:NO modes:@[NSRunLoopCommonModes]];
}
- (void)deliver:(NSValue *)value
{
  RFSystemCommand command;
  [value getValue:&command];
  [bridge_ remote:command.kind position:command.position loadID:loadID_];
}

#define HANDLER(command, handler, kind, enabled) \
- (NSInteger)handler:(id)input \
{ \
  int64_t position = -1; \
  if (kind == RF_MEDIA_SEEK) { \
    if (![input respondsToSelector:@selector(positionTime)]) return MPRemoteCommandHandlerStatusCommandFailed; \
    position = rf_ios_media_ms([(id<RFMediaRemoteRuntime>)input positionTime]); \
    if (position < 0) return MPRemoteCommandHandlerStatusCommandFailed; \
  } \
  [self enqueue:(RFSystemCommand){ kind, position }]; \
  return MPRemoteCommandHandlerStatusSuccess; \
}
/* The status values were added with MPRemoteCommandCenter. These handlers
 * are registered only when that class and the command selectors exist. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunguarded-availability"
RF_SYSTEM_COMMANDS(HANDLER)
#pragma clang diagnostic pop
#undef HANDLER

- (BOOL)acceptLegacyEvent:(UIEvent *)input
{
  if (!legacy_ || [input type] != UIEventTypeRemoteControl) return NO;
  int kind;
  switch ([input subtype]) {
  case UIEventSubtypeRemoteControlPlay: kind = RF_MEDIA_PLAY; break;
  case UIEventSubtypeRemoteControlPause: kind = RF_MEDIA_PAUSE; break;
  case UIEventSubtypeRemoteControlTogglePlayPause: kind = RFToggle; break;
  case UIEventSubtypeRemoteControlStop: kind = RF_MEDIA_STOP; break;
  case UIEventSubtypeRemoteControlPreviousTrack: kind = RF_MEDIA_PREV; break;
  case UIEventSubtypeRemoteControlNextTrack: kind = RF_MEDIA_NEXT; break;
  default: return NO;
  }
  [self enqueue:(RFSystemCommand){kind, -1}];
  return YES;
}
@end
// @relation(RF-SW-HELM-POD-003, scope=range_end)
// @relation(RF-SW-MEDIA-HELM-025, scope=range_end)

@implementation RFIOSMediaBridge
- (void)willResign:(NSNotification *)note
{
  (void)note;
  active = NO;
  [self updateSurface];
}
- (void)didBecome:(NSNotification *)note
{
  (void)note;
  active = YES;
  [self updateSurface];
}

// @relation(RF-SW-MEDIA-HELM-019, scope=range_start, role=Implementation)
// @relation(RF-SW-MEDIA-HELM-018, scope=range_start, role=Implementation)
- (void)updateSurface
{
  CGRect bounds = [host bounds];
  CGRect frame = CGRectZero;
  int w = 0, h = 0;
  if (load && picture && foreground && active && !podcast && !audioOnly && surface.visible &&
      surface.w > 0 && surface.h > 0) {
    if (fullscreen) frame = bounds;
    else if (!renderer || (SDL_GetRendererOutputSize(renderer, &w, &h) == 0 && w > 0 && h > 0)) {
      CGFloat sx = renderer ? CGRectGetWidth(bounds) / w : 1;
      CGFloat sy = renderer ? CGRectGetHeight(bounds) / h : 1;
      /* Translate the full image during presentation; clipping the rectangle
       * before layout would recompute aspect fit on every animation frame. */
      frame = CGRectMake(CGRectGetMinX(bounds) + surface.x * sx,
                         CGRectGetMinY(bounds) + surface.y * sy, surface.w * sx, surface.h * sy);
    }
  }
  if (CGRectIsNull(frame) || CGRectIsEmpty(frame)) {
    RDLPDetachVideoLayer(layer);
    [layer release]; layer = nil;
    [video removeFromSuperview];
    return;
  }
  if (!video) {
    video = [[UIView alloc] initWithFrame:frame];
    [video setBackgroundColor:[UIColor blackColor]];
    [video setClipsToBounds:YES];
    done = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    [done setTitle:NSLocalizedString(@"Done", nil) forState:UIControlStateNormal];
    [done setBackgroundColor:[UIColor colorWithWhite:0 alpha:0.75]];
    [done addTarget:self action:@selector(dismissFullscreen:) forControlEvents:UIControlEventTouchUpInside];
    [video addSubview:done];
  }
  if (renderer && !fullscreen && [host superview]) {
    UIView *parent = [host superview];
    if ([video superview] != parent) [parent insertSubview:video belowSubview:host];
    [video setBounds:CGRectMake(0, 0, CGRectGetWidth(frame), CGRectGetHeight(frame))];
    [video setTransform:[host transform]];
    [video setCenter:[host convertPoint:CGPointMake(CGRectGetMidX(frame), CGRectGetMidY(frame)) toView:parent]];
  } else {
    if ([video superview] != host) [host addSubview:video];
    [video setTransform:CGAffineTransformIdentity];
    [video setFrame:frame];
  }
  [video setUserInteractionEnabled:fullscreen];
  [done setHidden:!fullscreen];
  [done setFrame:CGRectMake(MAX(0, CGRectGetWidth(frame) - 88), 8, 80, 44)];
  if (!layer) {
    layer = [[AVPlayerLayer alloc] init];
    [[video layer] insertSublayer:layer atIndex:0];
  }
  RDLPPlaceVideoLayer(layer, [video bounds], fill ? AVLayerVideoGravityResizeAspectFill :
                      AVLayerVideoGravityResizeAspect, [load player]);
}
// @relation(RF-SW-MEDIA-HELM-018, scope=range_end)
// @relation(RF-SW-MEDIA-HELM-019, scope=range_end)

- (void)dismissFullscreen:(id)sender
{
  (void)sender;
  fullscreen = NO;
  [self updateSurface];
  [self remote:RF_MEDIA_FULLSCREEN position:-1 loadID:[load loadID]];
}

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
- (void)remote:(int)kind position:(int64_t)position loadID:(uint64_t)loadID
{
  if (!event || !loadID || loadID != [load loadID]) return;
  if (kind != RF_MEDIA_FULLSCREEN && loadID != now.load_id) return;
  if (kind == RFToggle) kind = now.playing ? RF_MEDIA_PAUSE : RF_MEDIA_PLAY;
  switch (kind) {
  case RF_MEDIA_PLAY: if (!now.can_play) return; break;
  case RF_MEDIA_PAUSE: if (!now.can_pause) return; break;
  case RF_MEDIA_SEEK: if (!now.can_seek) return; break;
  case RF_MEDIA_PREV: if (!now.can_prev) return; break;
  case RF_MEDIA_NEXT: if (!now.can_next) return; break;
  case RF_MEDIA_STOP: case RF_MEDIA_FULLSCREEN: break;
  default: return;
  }
  RFMediaPlayerEvent value = { .kind = RF_MEDIA_REMOTE, .load_id = loadID,
    .position_ms = -1, .duration_ms = -1,
    .command = { .kind = (RFMediaCommandKind)kind, .position_ms = position } };
  [self retain];
  event(context, &value);
  [self release];
}

- (void)clearNow
{
  if (now.load_id) [[MPNowPlayingInfoCenter defaultCenter] setNowPlayingInfo:nil];
  memset(&now, 0, sizeof(now));
  [remote invalidate];
  [remote release]; remote = nil;
}

// @relation(RF-SW-MEDIA-HELM-022, RF-SW-MEDIA-HELM-024, scope=range_start, role=Implementation)
static void deactivate_audio(void *context)
{
  (void)context;
  AVAudioSession *session = [AVAudioSession sharedInstance];
  /* Notify the interrupted app on both the old and newer audio-session API. */
  SEL selector = [session respondsToSelector:@selector(setActive:withOptions:error:)]
    ? @selector(setActive:withOptions:error:) : @selector(setActive:withFlags:error:);
  NSMethodSignature *signature = [session methodSignatureForSelector:selector];
  if (signature) {
    NSInvocation *call = [NSInvocation invocationWithMethodSignature:signature];
    BOOL active = NO;
    NSUInteger options = 1;
    NSError **error = NULL;
    [call setTarget:session];
    [call setSelector:selector];
    [call setArgument:&active atIndex:2];
    [call setArgument:&options atIndex:3];
    [call setArgument:&error atIndex:4];
    [call invoke];
  } else [session setActive:NO error:NULL];
}

- (void)clearReservation
{
  [reserved invalidate];
  [reserved release]; reserved = nil;
}

- (void)releaseIdleAudio
{
  if (!load) [self clearReservation];
  rf_ios_media_audio_cleanup(&audio, load != nil, deactivate_audio, NULL);
}

- (void)unload
{
  [self clearNow];
  RDLPDownloadedPlayerViewController *old = load;
  BOOL checkAudio = old != nil && audio.active;
  load = nil;
  picture = NO;
  [self updateSurface];
  if (![reserved hasPreparedReservation]) {
    [self clearReservation];
    [leaseQueue cancelAllOperations];
  }
  [old invalidate];
  [old release];
  if (checkAudio) {
    /* The shared session unloads then starts the successor in the same turn.
     * Drop the old item and lease now, but keep the OS audio session through
     * that handoff and the asynchronous preparation of the next item. */
    [self performSelector:@selector(releaseIdleAudio) withObject:nil afterDelay:0
                  inModes:@[NSRunLoopCommonModes]];
  }
}
// @relation(RF-SW-MEDIA-HELM-022, RF-SW-MEDIA-HELM-024, scope=range_end)
// @relation(RF-SW-HELM-POD-003, scope=range_end)

- (void)dealloc
{
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [done release]; [video release]; [host release]; [profile release];
  [super dealloc];
}
@end

struct RFMediaPlayer { RFIOSMediaBridge *bridge; };

/* The media IPA selects this UIApplication subclass. Legacy transport must
 * not depend on a player view retaining first responder while a native
 * editor has focus or UIKit takes the window off-screen. Normal input and
 * modern MPRemoteCommandCenter events keep their existing routes. */
@interface RFMediaApplication : UIApplication
@end
@implementation RFMediaApplication
- (void)sendEvent:(UIEvent *)event
{
  if (activePlayer && [activePlayer->bridge->remote acceptLegacyEvent:event]) return;
  [super sendEvent:event];
}
- (void)remoteControlReceivedWithEvent:(UIEvent *)event
{
  if (activePlayer && [activePlayer->bridge->remote acceptLegacyEvent:event]) return;
  [super remoteControlReceivedWithEvent:event];
}
@end

static void player_event(void *context, const RFMediaPlayerEvent *value)
{
  RFIOSMediaBridge *bridge = context;
  if (!bridge->event || !value->load_id || value->load_id != [bridge->load loadID]) return;
  if (value->kind == RF_MEDIA_READY || value->kind == RF_MEDIA_FAILED) {
    bridge->picture = value->kind == RF_MEDIA_READY;
    [bridge updateSurface];
  }
  /* Shared policy can unload synchronously or install a new load. */
  [bridge retain];
  RFMediaPlayerEventFn sink = bridge->event;
  sink(bridge->context, value);
  [bridge release];
}

RFMediaResult rf_media_player_open(RFMediaPlayer **out, RFMediaPlayerEventFn event, void *context)
{
  if (!out || !event) return RF_MEDIA_INVALID;
  *out = NULL;
  if (activePlayer) return RF_MEDIA_BUSY;
  if (!mountedHost) return RF_MEDIA_INVALID;
  RFMediaPlayer *player = calloc(1, sizeof(*player));
  RFIOSMediaBridge *bridge = [[RFIOSMediaBridge alloc] init];
  if (!leaseQueue) {
    leaseQueue = [[NSOperationQueue alloc] init];
    [leaseQueue setMaxConcurrentOperationCount:1];
  }
  if (!player || !bridge || !leaseQueue) {
    free(player);
    [bridge release];
    return RF_MEDIA_NOMEM;
  }
  bridge->host = [mountedHost retain];
  bridge->renderer = mountedRenderer;
  bridge->profile = [mountedProfile retain];
  bridge->files = mountedFiles;
  bridge->event = event;
  bridge->context = context;
  bridge->foreground = YES;
  bridge->active = [[UIApplication sharedApplication] applicationState] != UIApplicationStateBackground;
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  [center addObserver:bridge selector:@selector(willResign:)
                 name:UIApplicationWillResignActiveNotification object:nil];
  [center addObserver:bridge selector:@selector(didBecome:)
                 name:UIApplicationDidBecomeActiveNotification object:nil];
  player->bridge = bridge;
  *out = activePlayer = player;
  return RF_MEDIA_OK;
}

static BOOL valid_copy(const RFMediaCopy *copy)
{
  return copy && copy->bytes &&
      valid_text(copy->item.scope, sizeof(copy->item.scope), YES) &&
      valid_text(copy->item.id, sizeof(copy->item.id), YES) &&
      valid_text(copy->representation.scope, sizeof(copy->representation.scope), YES) &&
      valid_text(copy->representation.id, sizeof(copy->representation.id), YES) &&
      valid_text(copy->revision, sizeof(copy->revision), YES) &&
      valid_text(copy->mime, sizeof(copy->mime), YES);
}

int rf_media_player_can_reserve(RFMediaPlayer *player)
{
  return player && [player->bridge->load canReserve];
}

void rf_media_player_reserve(RFMediaPlayer *player, const RFMediaCopy *copy)
{
  if (!player) return;
  RFIOSMediaBridge *bridge = player->bridge;
  if (!copy) { [bridge clearReservation]; return; }
  if (!rf_media_player_can_reserve(player) || !valid_copy(copy) ||
      strcmp(copy->item.scope, "podcast") ||
      strcmp(copy->representation.scope, "podcast") || strncmp(copy->mime, "audio/", 6) ||
      [bridge->reserved matchesReservation:copy]) return;
  [bridge clearReservation];
  [leaseQueue cancelAllOperations]; /* the audible load is already resolved */
  bridge->reserved = [[RDLPDownloadedPlayerViewController alloc]
      initWithLoadID:0 copy:copy start:0 profile:bridge->profile files:&bridge->files
      event:player_event context:bridge];
  [bridge->reserved reserveOnQueue:leaseQueue];
}

RFMediaResult rf_media_player_load(RFMediaPlayer *player, uint64_t loadID,
                                    const RFMediaCopy *copy, int64_t start)
{
  if (!player || !loadID || start < 0 || !valid_copy(copy)) return RF_MEDIA_INVALID;
  RFIOSMediaBridge *bridge = player->bridge;
  if (loadID == [bridge->load loadID]) return RF_MEDIA_INVALID;
  /* Reject an unavailable decoder before acquiring a lease or displacing
   * the current item. There is no legacy QuickTime fallback. */
  if (!NSClassFromString(@"AVAudioSession") ||
      (strcmp(copy->item.scope, "podcast") &&
       (!NSClassFromString(@"AVPlayer") || !NSClassFromString(@"AVPlayerLayer"))))
    return RF_MEDIA_UNSUPPORTED;
  /* Keep the normal foreground decoder selection (and its format and
   * rate capabilities). The reserved legacy decoder is a lifecycle fallback. */
  BOOL prepared = (!bridge->active || !bridge->foreground) &&
      [bridge->reserved hasPreparedReservation] && [bridge->reserved matchesReservation:copy];
  RDLPDownloadedPlayerViewController *load;
  if (prepared) {
    load = bridge->reserved;
    bridge->reserved = nil;
  } else {
    [bridge clearReservation];
    load = [[RDLPDownloadedPlayerViewController alloc]
      initWithLoadID:loadID copy:copy start:start profile:bridge->profile files:&bridge->files
      event:player_event context:bridge];
  }
  if (!load) return RF_MEDIA_NOMEM;
  [bridge unload];
  bridge->load = load;
  // @relation(RF-SW-HELM-POD-003, scope=line, role=Implementation)
  bridge->podcast = !strcmp(copy->item.scope, "podcast");
  [bridge updateSurface];
  if (prepared) [load claimReservation:loadID start:start];
  else [load prepareOnQueue:leaseQueue];
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_player_control(RFMediaPlayer *player, uint64_t loadID,
                                      uint64_t serial, const RFMediaCommand *command)
{
  if (!player || !loadID || !serial || !command) return RF_MEDIA_INVALID;
  RFIOSMediaBridge *bridge = player->bridge;
  if (loadID != [bridge->load loadID]) return RF_MEDIA_STALE;
  switch (command->kind) {
  case RF_MEDIA_AUDIO_ONLY: bridge->audioOnly = command->enabled != 0; break;
  case RF_MEDIA_FULLSCREEN:
    if (bridge->podcast && command->enabled) return RF_MEDIA_UNSUPPORTED;
    bridge->fullscreen = command->enabled != 0;
    break;
  case RF_MEDIA_FILL: bridge->fill = command->enabled != 0; break;
  case RF_MEDIA_PLAY: case RF_MEDIA_PAUSE: case RF_MEDIA_SEEK: case RF_MEDIA_RATE:
    return [bridge->load control:command serial:serial audio:&bridge->audio];
  default: return RF_MEDIA_INVALID;
  }
  [bridge updateSurface];
  return RF_MEDIA_OK;
}

void rf_ios_media_ui_yield(void)
{
  if (activePlayer) [activePlayer->bridge->load uiDidYield];
}

void rf_media_player_surface(RFMediaPlayer *player, const RFMediaSurface *surface)
{
  RFIOSMediaBridge *bridge = player->bridge;
  bridge->surface = *surface;
  [bridge updateSurface];
}

static void set_string(NSMutableDictionary *info, NSString *key, const char *text, size_t cap)
{
  if (valid_text(text, cap, YES)) [info setObject:[NSString stringWithUTF8String:text] forKey:key];
}

// @relation(RF-SW-MEDIA-HELM-025, scope=range_start, role=Implementation)
// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
void rf_media_player_now(RFMediaPlayer *player, const RFMediaNow *now)
{
  RFIOSMediaBridge *bridge = player->bridge;
#ifdef RF_BENCH_PLAYERS
  /* The standalone benchmark must not take ownership of system media controls. */
  now = NULL;
#endif
  if (!now) { [bridge clearNow]; return; }
  if (!now->load_id || now->load_id != [bridge->load loadID]) return;
  if (bridge->now.load_id != now->load_id) [bridge clearNow];
  bridge->now = *now;
  NSMutableDictionary *info = [[NSMutableDictionary alloc] init];
  set_string(info, MPMediaItemPropertyTitle, now->label.title, sizeof(now->label.title));
  set_string(info, MPMediaItemPropertyArtist, now->label.channel, sizeof(now->label.channel));
  if (now->duration_ms >= 0)
    [info setObject:@(now->duration_ms / 1000.0) forKey:MPMediaItemPropertyPlaybackDuration];
  if (now->position_ms >= 0)
    [info setObject:@(now->position_ms / 1000.0) forKey:MPNowPlayingInfoPropertyElapsedPlaybackTime];
  [info setObject:@(now->playing && isfinite(now->rate) ? now->rate : 0.0)
           forKey:MPNowPlayingInfoPropertyPlaybackRate];
  const RFMediaKey *key = &now->label.artwork;
  if (key->id[0]) for (unsigned i=0;i<RF_MEDIA_ARTWORK_SLOTS;++i) {
    if (artworkSlots[i].image && !strcmp(artworkSlots[i].key.scope,key->scope) &&
        !strcmp(artworkSlots[i].key.id,key->id)) {
      [info setObject:artworkSlots[i].image forKey:MPMediaItemPropertyArtwork];
      break;
    }
  }
  [[MPNowPlayingInfoCenter defaultCenter] setNowPlayingInfo:info];
  [info release];
  if (!bridge->remote) bridge->remote = [[RFMediaRemoteTarget alloc]
    initWithBridge:bridge loadID:now->load_id];
  [bridge->remote update:now];
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)

static MPMediaItemArtwork *newArtwork(const unsigned char *rgba,int w,int h)
{
  CFDataRef data=CFDataCreate(NULL,rgba,(CFIndex)w*h*4);
  if (!data) return nil;
  CGDataProviderRef provider=CGDataProviderCreateWithCFData(data);
  CGColorSpaceRef color=CGColorSpaceCreateDeviceRGB();
  CGImageRef raster=provider && color ? CGImageCreate(w,h,8,32,(size_t)w*4,color,
    kCGBitmapByteOrder32Big | kCGImageAlphaLast,provider,NULL,false,kCGRenderingIntentDefault) : NULL;
  MPMediaItemArtwork *art=nil;
  if (raster) {
    UIImage *image=[[UIImage alloc] initWithCGImage:raster];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    /* The legacy runtime predates initWithBoundsSize:requestHandler:. */
    if (image) art=[[MPMediaItemArtwork alloc] initWithImage:image];
#pragma clang diagnostic pop
    [image release];
    CGImageRelease(raster);
  }
  if (color) CGColorSpaceRelease(color);
  if (provider) CGDataProviderRelease(provider);
  CFRelease(data);
  return art;
}

void rf_media_platform_artwork(unsigned slot,const RFMediaKey *key,const unsigned char *rgba,int w,int h)
{
  if (!activePlayer || slot>=RF_MEDIA_ARTWORK_SLOTS) return;
  RFIOSMediaBridge *bridge=activePlayer->bridge;
  RFMediaKey previous=artworkSlots[slot].key;
  [artworkSlots[slot].image release];
  artworkSlots[slot].key=(RFMediaKey){0};
  artworkSlots[slot].image=nil;
  if (key && rgba && w>0 && h>0 && w<=512 && h<=512) {
    artworkSlots[slot].key=*key;
    artworkSlots[slot].image=newArtwork(rgba,w,h);
  }
  const RFMediaKey *current=&bridge->now.label.artwork;
  if (bridge->now.load_id && current->id[0] &&
      ((!strcmp(previous.scope,current->scope) && !strcmp(previous.id,current->id)) ||
       (key && !strcmp(key->scope,current->scope) && !strcmp(key->id,current->id))))
    rf_media_player_now(activePlayer,&bridge->now);
}
// @relation(RF-SW-MEDIA-HELM-025, scope=range_end)

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
void rf_media_player_foreground(RFMediaPlayer *player, int foreground)
{
  /* Hide the surface without stopping the shared audio transport. */
  player->bridge->foreground = foreground != 0;
  [player->bridge updateSurface];
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)

void rf_media_player_unload(RFMediaPlayer *player, uint64_t loadID)
{
  if (loadID && loadID == [player->bridge->load loadID]) [player->bridge unload];
}

void rf_media_player_close(RFMediaPlayer *player)
{
  RFIOSMediaBridge *bridge = player->bridge;
  bridge->event = NULL;
  bridge->context = NULL;
  [bridge unload];
  [NSObject cancelPreviousPerformRequestsWithTarget:bridge selector:@selector(releaseIdleAudio) object:nil];
  [bridge releaseIdleAudio];
  for (unsigned i=0;i<RF_MEDIA_ARTWORK_SLOTS;++i) rf_media_platform_artwork(i,NULL,NULL,0,0);
  [bridge release];
  activePlayer = NULL;
  free(player);
}
