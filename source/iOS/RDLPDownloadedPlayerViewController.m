#import "RDLPDownloadedPlayerViewController.h"
#import <QuartzCore/QuartzCore.h>
#include "media_sample.h"
#include <float.h>

/* Selector-based AVAudioSession fallback for iOS 5. Use the weak-imported
 * notification only if its data symbol exists on the running system. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunguarded-availability"
static NSString *interruption_name(void)
{
#if __IPHONE_OS_VERSION_MIN_REQUIRED < 60000
  return &AVAudioSessionInterruptionNotification ? AVAudioSessionInterruptionNotification : nil;
#else
  return AVAudioSessionInterruptionNotification;
#endif
}
static BOOL read_interruption(NSNotification *note, BOOL *began, BOOL *resumable)
{
  if (!interruption_name()) return NO;
  NSDictionary *values = [note userInfo];
  NSNumber *type = [values objectForKey:AVAudioSessionInterruptionTypeKey];
  if (!type) return NO;
  *began = [type unsignedIntegerValue] == AVAudioSessionInterruptionTypeBegan;
  *resumable = ([[values objectForKey:AVAudioSessionInterruptionOptionKey] unsignedIntegerValue] &
                AVAudioSessionInterruptionOptionShouldResume) != 0;
  return YES;
}
#pragma clang diagnostic pop

static void enqueue_main(id target, SEL selector, id object)
{
  if ([NSThread isMainThread])
    [target performSelector:selector withObject:object afterDelay:0
                    inModes:@[NSRunLoopCommonModes]];
  else [target performSelectorOnMainThread:selector withObject:object
                             waitUntilDone:NO modes:@[NSRunLoopCommonModes]];
}

@protocol RFSlowPlaybackItem
- (BOOL)canPlaySlowForward;
@end

/* Storage releases the lease only after the item/player has been detached.
 * This object also owns late resolutions whose UI load has already closed. */
@interface RFLocalResolution : NSObject {
@public
  RFMediaResult result;
  RFIOSMediaLease lease;
  void (*relinquish)(RFIOSMediaLease *);
}
@end
@implementation RFLocalResolution
- (void)dealloc
{
  if (result == RF_MEDIA_OK) relinquish(&lease);
  [super dealloc];
}
@end

typedef enum { Resolving, Preparing, InitialSeek, Ready, Terminal } RFLoadPhase;
typedef enum { NoCommand, Playing, Pausing, Seeking, Rating } RFPendingControl;

@implementation RDLPDownloadedPlayerViewController {
  uint64_t loadID_, serial_;
  RFMediaCopy copy_;
  NSString *profile_;
  RFIOSMediaFiles files_;
  RFMediaPlayerEventFn event_;
  void *context_;
  RFLocalResolution *local_;
  AVPlayerItem *item_;
  AVPlayer *player_;
  NSTimer *timer_;
  RFLoadPhase phase_;
  RFPendingControl pending_;
  BOOL activeAudio_, interrupted_, wantsPlay_;
  int64_t initial_, seekTarget_, anchor_;
  int64_t lastPosition_, lastDuration_;
  float selectedRate_;
  CFTimeInterval deadline_, lastSample_;
}

- (id)initWithLoadID:(uint64_t)loadID copy:(const RFMediaCopy *)copy
             start:(int64_t)start profile:(NSString *)profile
             files:(const RFIOSMediaFiles *)files event:(RFMediaPlayerEventFn)event
           context:(void *)context
{
  self = [super init];
  if (self) {
    loadID_ = loadID;
    copy_ = *copy;
    initial_ = start;
    profile_ = [profile copy];
    files_ = *files;
    event_ = event;
    context_ = context;
    selectedRate_ = 1;
    lastPosition_ = lastDuration_ = -1;
  }
  return self;
}

- (uint64_t)loadID { return loadID_; }
- (AVPlayer *)player { return player_; }
- (int64_t)position
{
  return item_ ? rf_ios_media_ms(CMTimeGetSeconds([item_ currentTime])) : -1;
}
- (int64_t)duration
{
  return item_ ? rf_ios_media_ms(CMTimeGetSeconds([item_ duration])) : -1;
}

- (RFMediaPlayerEvent)event:(RFMediaEventKind)kind serial:(uint64_t)serial
{
  float actualRate = [player_ rate];
  RFMediaPlayerEvent value = { .kind = kind, .load_id = loadID_, .serial = serial,
    .position_ms = [self position], .duration_ms = [self duration],
    .rate = actualRate > 0 ? actualRate : selectedRate_ };
  if (value.position_ms < 0) value.position_ms = lastPosition_;
  if (value.duration_ms < 0) value.duration_ms = lastDuration_;
  return value;
}

- (void)emit:(RFMediaPlayerEvent)value
{
  if (!event_) return;
  lastPosition_ = value.position_ms;
  lastDuration_ = value.duration_ms;
  /* The recipient may detach this load before returning. */
  [self retain];
  event_(context_, &value);
  [self release];
}

- (void)deliverSample:(NSValue *)wrapped
{
  if (!event_ || phase_ != Ready) return;
  RFMediaPlayerEvent value;
  [wrapped getValue:&value];
  [self emit:value];
}

- (void)stopTimer
{
  [timer_ invalidate];
  [timer_ release];
  timer_ = nil;
}

- (void)finish:(RFMediaEventKind)kind error:(RFMediaResult)error serial:(uint64_t)serial
{
  if (!event_ || phase_ == Terminal) return;
  // @relation(RF-SW-MEDIA-HELM-023, scope=line, role=Implementation)
  RFMediaPlayerEvent value = [self event:kind serial:serial];
  value.error = error;
  phase_ = Terminal;
  wantsPlay_ = NO;
  [self stopTimer];
  [player_ pause];
  [item_ cancelPendingSeeks];
  [self emit:value];
}

- (void)resolve:(id)unused
{
  (void)unused;
  NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
  RFLocalResolution *local = [[RFLocalResolution alloc] init];
  if (local) {
    local->relinquish = files_.release;
    local->result = files_.acquire([profile_ UTF8String], &copy_, &local->lease);
    [self performSelectorOnMainThread:@selector(resolved:) withObject:local
                        waitUntilDone:NO modes:@[NSRunLoopCommonModes]];
    [local release];
  }
  [pool drain];
}

// @relation(RF-SW-MEDIA-HELM-022, scope=range_start, role=Implementation)
- (void)prepareOnQueue:(NSOperationQueue *)queue
{
  deadline_ = CACurrentMediaTime() + 20;
  timer_ = [[NSTimer alloc] initWithFireDate:[NSDate dateWithTimeIntervalSinceNow:0.1]
                                  interval:0.1 target:self selector:@selector(sample:)
                                  userInfo:nil repeats:YES];
  [[NSRunLoop mainRunLoop] addTimer:timer_ forMode:NSRunLoopCommonModes];
  NSInvocationOperation *op = [[NSInvocationOperation alloc] initWithTarget:self
                                                  selector:@selector(resolve:) object:nil];
  [queue addOperation:op];
  [op release];
}

// @relation(RF-SW-MEDIA-HELM-014, scope=range_start, role=Implementation)
- (void)resolved:(RFLocalResolution *)local
{
  if (!event_ || phase_ != Resolving) return;
  if (local->result != RF_MEDIA_OK) {
    [self finish:RF_MEDIA_FAILED error:(local->result < 0 ? local->result : RF_MEDIA_IO) serial:0];
    return;
  }
  const char *path = local->lease.path;
  NSString *filename = path && path[0] == '/' ? [NSString stringWithUTF8String:path] : nil;
  if (!filename) {
    [self finish:RF_MEDIA_FAILED error:RF_MEDIA_CORRUPT serial:0];
    return;
  }
  local_ = [local retain];
  NSURL *url = [NSURL fileURLWithPath:filename isDirectory:NO];
  AVURLAsset *asset = [AVURLAsset URLAssetWithURL:url options:@{
    AVURLAssetReferenceRestrictionsKey: @(AVAssetReferenceRestrictionForbidAll)
  }];
  item_ = asset ? [[AVPlayerItem alloc] initWithAsset:asset] : nil;
  player_ = item_ ? [[AVPlayer alloc] initWithPlayerItem:item_] : nil;
  if (!player_ || !item_) {
    [self finish:RF_MEDIA_FAILED error:RF_MEDIA_NOMEM serial:0];
    return;
  }
  [player_ setActionAtItemEnd:AVPlayerActionAtItemEndPause];
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  [center addObserver:self selector:@selector(itemNotification:)
                 name:AVPlayerItemDidPlayToEndTimeNotification object:item_];
  [center addObserver:self selector:@selector(itemNotification:)
                 name:AVPlayerItemFailedToPlayToEndTimeNotification object:item_];
  NSString *name = interruption_name();
  if (name) [center addObserver:self selector:@selector(interruption:)
                           name:name object:[AVAudioSession sharedInstance]];
  phase_ = Preparing;
  deadline_ = CACurrentMediaTime() + 20;
}
// @relation(RF-SW-MEDIA-HELM-014, scope=range_end)
// @relation(RF-SW-MEDIA-HELM-022, scope=range_end)

- (BOOL)failed
{
  return [item_ status] == AVPlayerItemStatusFailed || [player_ status] == AVPlayerStatusFailed;
}

- (void)itemNotification:(NSNotification *)note
{
  /* Queue even on main: AVFoundation can notify inside a player method. */
  enqueue_main(self, @selector(deliverItemNotification:), note);
}

- (void)deliverItemNotification:(NSNotification *)note
{
  if (!event_ || [note object] != item_) return;
  if ([[note name] isEqualToString:AVPlayerItemFailedToPlayToEndTimeNotification] || [self failed]) {
    [self finish:RF_MEDIA_FAILED error:RF_MEDIA_IO serial:serial_];
    return;
  }
  if (phase_ != Ready || !wantsPlay_ || pending_ == Seeking || interrupted_) return;
  int64_t position = [self position];
  if (pending_ == Playing && (anchor_ < 0 || position <= anchor_)) return;
  /* Short items can reach EOF before the first timer sample. The actual end
   * and advanced playhead confirm that PLAY, even though rate is now zero. */
  [self retain];
  if (pending_ == Playing && position > anchor_ && anchor_ >= 0) {
    RFMediaPlayerEvent started = [self event:RF_MEDIA_STARTED serial:serial_];
    started.position_ms = anchor_;
    serial_ = 0;
    pending_ = NoCommand;
    [self emit:started];
  }
  if (wantsPlay_ && pending_ != Seeking && !interrupted_)
    [self finish:RF_MEDIA_ENDED error:RF_MEDIA_OK serial:0];
  [self release];
}

- (void)beginSeek:(int64_t)target
{
  int64_t duration = [self duration];
  CMTime time = CMTimeMake(target, 1000);
  if (duration >= 0 && target >= duration) {
    target = duration;
    time = [item_ duration];
  }
  seekTarget_ = target;
  deadline_ = CACurrentMediaTime() + 10;
  if (rf_ios_media_seek_reached([self position], seekTarget_)) return;
  /* Legacy path does not require Blocks. The one outstanding seek is
   * acknowledged only after the paused engine reports the target time. */
  [item_ seekToTime:time toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero];
}

- (void)sample:(NSTimer *)timer
{
  (void)timer;
  if (!event_ || phase_ == Terminal) return;
  if ([self failed]) {
    [self finish:RF_MEDIA_FAILED error:RF_MEDIA_IO serial:serial_];
    return;
  }
  CFTimeInterval now = CACurrentMediaTime();
  if (phase_ == Preparing && [item_ status] == AVPlayerItemStatusReadyToPlay) {
    phase_ = InitialSeek;
    [self beginSeek:initial_];
  }
  int64_t position = [self position];
  if (phase_ == InitialSeek && rf_ios_media_seek_reached(position, seekTarget_)) {
    phase_ = Ready;
    [self emit:[self event:RF_MEDIA_READY serial:0]];
    return;
  }
  if (phase_ != Ready) {
    if (now >= deadline_) [self finish:RF_MEDIA_FAILED error:RF_MEDIA_IO serial:0];
    return;
  }

  RFMediaEventKind kind = RF_MEDIA_POSITION;
  float actualRate = [player_ rate];
  switch (pending_) {
  case Playing:
    if (!rf_ios_media_has_started(anchor_, position, actualRate)) goto waiting;
    kind = RF_MEDIA_STARTED;
    break;
  case Pausing:
    if (actualRate != 0) goto waiting;
    kind = RF_MEDIA_PAUSED;
    break;
  case Seeking:
    if (!rf_ios_media_seek_reached(position, seekTarget_)) goto waiting;
    if (wantsPlay_ && !interrupted_) [player_ setRate:selectedRate_];
    break;
  case Rating:
    if (wantsPlay_ && actualRate != selectedRate_) goto waiting;
    break;
  case NoCommand:
    if (now - lastSample_ < 0.5 ||
        (position == lastPosition_ && [self duration] == lastDuration_)) return;
    lastSample_ = now;
    [self emit:[self event:RF_MEDIA_POSITION serial:0]];
    return;
  }
  {
    RFMediaPlayerEvent value = [self event:kind serial:serial_];
    if (kind == RF_MEDIA_STARTED) value.position_ms = anchor_;
    if (pending_ == Seeking) value.position_ms = position;
    pending_ = NoCommand;
    serial_ = 0;
    [self emit:value];
  }
  return;
waiting:
  if (now >= deadline_) [self finish:RF_MEDIA_FAILED error:RF_MEDIA_IO serial:serial_];
}

- (BOOL)activateAudio
{
  AVAudioSession *audio = [AVAudioSession sharedInstance];
  if (![audio setCategory:AVAudioSessionCategoryPlayback error:NULL]) return NO;
  if (!interruption_name()) [audio performSelector:@selector(setDelegate:) withObject:self];
  if (![audio setActive:YES error:NULL]) {
    if (!interruption_name()) [audio performSelector:@selector(setDelegate:) withObject:nil];
    return NO;
  }
  activeAudio_ = YES;
  return YES;
}

- (RFMediaResult)control:(const RFMediaCommand *)command serial:(uint64_t)serial
{
  if (phase_ != Ready) return RF_MEDIA_BUSY;
  if (pending_ != NoCommand && command->kind != RF_MEDIA_PAUSE) return RF_MEDIA_BUSY;
  switch (command->kind) {
  case RF_MEDIA_PLAY:
    if (interrupted_) return RF_MEDIA_BUSY;
    anchor_ = [self position];
    if (anchor_ < 0) return RF_MEDIA_BUSY;
    if (![self activateAudio]) return RF_MEDIA_IO;
    wantsPlay_ = YES;
    pending_ = Playing;
    [player_ setRate:selectedRate_];
    break;
  case RF_MEDIA_PAUSE:
    wantsPlay_ = NO;
    if (pending_ == Seeking) [item_ cancelPendingSeeks];
    pending_ = Pausing;
    [player_ pause];
    break;
  case RF_MEDIA_SEEK:
    if (command->position_ms < 0) return RF_MEDIA_INVALID;
    pending_ = Seeking;
    [player_ pause];
    [self beginSeek:command->position_ms];
    break;
  case RF_MEDIA_RATE: {
    if (!isfinite(command->rate) || command->rate < FLT_MIN || command->rate > FLT_MAX)
      return RF_MEDIA_INVALID;
    float rate = (float)command->rate;
    if (rate > 1 && ![item_ canPlayFastForward]) return RF_MEDIA_UNSUPPORTED;
    if (rate < 1 && (![item_ respondsToSelector:@selector(canPlaySlowForward)] ||
                     ![(id<RFSlowPlaybackItem>)item_ canPlaySlowForward])) return RF_MEDIA_UNSUPPORTED;
    selectedRate_ = rate;
    if (!wantsPlay_ || interrupted_) {
      /* A paused speed selection is complete, but the acknowledgement still
       * crosses the event loop. It must not block the following PLAY. */
      RFMediaPlayerEvent value = [self event:RF_MEDIA_POSITION serial:serial];
      enqueue_main(self, @selector(deliverSample:),
                   [NSValue value:&value withObjCType:@encode(RFMediaPlayerEvent)]);
      return RF_MEDIA_OK;
    }
    pending_ = Rating;
    [player_ setRate:selectedRate_];
    break;
  }
  default: return RF_MEDIA_INVALID;
  }
  serial_ = serial;
  deadline_ = CACurrentMediaTime() + 10;
  return RF_MEDIA_OK;
}

// @relation(RF-SW-MEDIA-HELM-024, scope=range_start, role=Implementation)
// @relation(RF-SW-MEDIA-HELM-026, scope=range_start, role=Implementation)
- (void)interruption:(NSNotification *)note
{
  BOOL began, resumable;
  if (read_interruption(note, &began, &resumable))
    [self queueInterruption:began resumable:resumable];
}
- (void)beginInterruption { [self queueInterruption:YES resumable:NO]; }
- (void)endInterruption { [self queueInterruption:NO resumable:NO]; }
- (void)endInterruptionWithFlags:(NSUInteger)flags
{
  [self queueInterruption:NO resumable:(flags & 1U) != 0];
}
- (void)queueInterruption:(BOOL)began resumable:(BOOL)resumable
{
  enqueue_main(self, @selector(deliverInterruption:), @(began ? 2 : resumable ? 1 : 0));
}
- (void)deliverInterruption:(NSNumber *)state
{
  if (!event_ || phase_ != Ready || !activeAudio_) return;
  BOOL began = [state intValue] == 2;
  if (interrupted_ == began) return;
  RFMediaPlayerEvent value = [self event:(began ? RF_MEDIA_INTERRUPTED : RF_MEDIA_INTERRUPTION_ENDED)
                                  serial:0];
  interrupted_ = began;
  if (began) {
    wantsPlay_ = NO;
    if (pending_ == Seeking) [item_ cancelPendingSeeks];
    pending_ = NoCommand;
    serial_ = 0;
    [player_ pause];
  } else value.may_resume = [state boolValue];
  /* The session alone decides whether to request a new PLAY. */
  [self emit:value];
}
// @relation(RF-SW-MEDIA-HELM-026, scope=range_end)
// @relation(RF-SW-MEDIA-HELM-024, scope=range_end)

- (void)invalidate
{
  event_ = NULL;
  context_ = NULL;
  [self stopTimer];
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [player_ pause];
  [item_ cancelPendingSeeks];
  [player_ replaceCurrentItemWithPlayerItem:nil];
  [player_ release]; player_ = nil;
  [item_ release]; item_ = nil;
  [local_ release]; local_ = nil;
  if (activeAudio_) {
    AVAudioSession *audio = [AVAudioSession sharedInstance];
    if (!interruption_name()) [audio performSelector:@selector(setDelegate:) withObject:nil];
    /* Notify the interrupted app on both the old and newer audio-session API. */
    SEL selector = [audio respondsToSelector:@selector(setActive:withOptions:error:)]
      ? @selector(setActive:withOptions:error:) : @selector(setActive:withFlags:error:);
    NSMethodSignature *signature = [audio methodSignatureForSelector:selector];
    if (signature) {
      NSInvocation *call = [NSInvocation invocationWithMethodSignature:signature];
      BOOL active = NO;
      NSUInteger options = 1;
      NSError **error = NULL;
      [call setTarget:audio];
      [call setSelector:selector];
      [call setArgument:&active atIndex:2];
      [call setArgument:&options atIndex:3];
      [call setArgument:&error atIndex:4];
      [call invoke];
    } else [audio setActive:NO error:NULL];
    activeAudio_ = NO;
  }
}

- (void)dealloc
{
  /* The owner invalidates on the main thread. An outstanding storage task
   * may hold the last retain and finish deallocation on its background lane. */
  [profile_ release];
  [super dealloc];
}
@end
