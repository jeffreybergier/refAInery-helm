#import "RDLPDownloadedPlayerViewController.h"
#import <QuartzCore/QuartzCore.h>
#include "media_sample.h"
#include "media_mp3.h"
#include <dispatch/dispatch.h>
#include <float.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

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
  NSData *legacyFile;
  size_t legacyOffset;
}
@end
@implementation RFLocalResolution
- (void)dealloc
{
  [legacyFile release];
  if (result == RF_MEDIA_OK) relinquish(&lease);
  [super dealloc];
}
@end

// @relation(RF-SW-HELM-POD-002, RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
static NSString *memory_audio_type(const char *mime)
{
  return !strcmp(mime, "audio/mpeg") ? @"public.mp3" :
         !strcmp(mime, "audio/mp4") ? @"public.mpeg-4-audio" :
         !strcmp(mime, "audio/aac") ? @"public.aac-audio" :
         !strcmp(mime, "audio/wav") ? @"com.microsoft.waveform-audio" :
         !strcmp(mime, "audio/flac") ? @"org.xiph.flac" : nil;
}

/* The resolution owns both leased bytes and any mapped file. Keep it
 * alive as long as even a decoder-retained NSData view needs those bytes. */
static const void *retain_memory_lease(const void *lease) { return [(id)lease retain]; }
static void release_memory_lease(const void *lease) { [(id)lease release]; }
static void defer_memory_free(void *bytes, void *lease) { (void)bytes; (void)lease; }

static CFDataRef new_memory_data(RFLocalResolution *local, const unsigned char *bytes,
                                CFIndex length) CF_RETURNS_RETAINED;
static CFDataRef new_memory_data(RFLocalResolution *local, const unsigned char *bytes,
                                CFIndex length)
{
  CFAllocatorContext context = { .info = local, .retain = retain_memory_lease,
    .release = release_memory_lease, .deallocate = defer_memory_free };
  CFAllocatorRef owner = CFAllocatorCreate(NULL, &context);
  if (!owner) return NULL;
  CFDataRef data = CFDataCreateWithBytesNoCopy(NULL, bytes, length, owner);
  CFRelease(owner);
  return data;
}

static NSURL *lease_url(RFLocalResolution *local)
{
  const char *path = local->lease.path;
  if (local->lease.memory || !path || path[0] != '/') return nil;
  NSString *filename = [NSString stringWithUTF8String:path];
  return filename ? [NSURL fileURLWithPath:filename isDirectory:NO] : nil;
}

static void inspect_legacy_mp3(RFLocalResolution *local, uint64_t length)
{
  /* Map on the lease queue, never rewrite the retained file or create a
   * second copy. If mapping is unavailable use the normal AVPlayer path. */
  if (length > LONG_MAX) return;
  NSURL *url = lease_url(local);
  if (!url) return;
  NSData *file = [[NSData alloc] initWithContentsOfURL:url options:NSDataReadingMappedAlways error:NULL];
  if ([file length] == length)
    local->legacyOffset = rf_ios_mp3_legacy_offset([file bytes], [file length]);
  if (local->legacyOffset) local->legacyFile = file;
  else [file release];
}

@protocol RFMemoryLoadRuntime
- (BOOL)requestsAllDataToEndOfResource; /* optional on modern iOS */
@end

@interface RFMemoryAudio : NSObject <AVAssetResourceLoaderDelegate> {
  RFLocalResolution *local_;
  NSUInteger length_;
  NSString *type_;
}
- (id)initWithLocal:(RFLocalResolution *)local length:(NSUInteger)length type:(NSString *)type;
@end

/* Use the resource loader and time pitch only when the iOS 7 selectors
 * exist. Older devices open leased bytes with AVAudioPlayer instead. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunguarded-availability"
static BOOL memory_playback_available(void)
{
  return [NSClassFromString(@"AVAssetResourceLoadingRequest")
      instancesRespondToSelector:@selector(contentInformationRequest)] &&
    [NSData instancesRespondToSelector:@selector(initWithBytesNoCopy:length:deallocator:)];
}

static void podcast_time_pitch(AVPlayerItem *item)
{
  if ([item respondsToSelector:@selector(setAudioTimePitchAlgorithm:)])
    [item setAudioTimePitchAlgorithm:AVAudioTimePitchAlgorithmTimeDomain];
}

@implementation RFMemoryAudio
- (id)initWithLocal:(RFLocalResolution *)local length:(NSUInteger)length type:(NSString *)type
{
  self = [super init];
  if (self) {
    type_ = [type copy];
    length_ = length;
    local_ = [local retain];
  }
  return self;
}

- (BOOL)resourceLoader:(AVAssetResourceLoader *)loader
    shouldWaitForLoadingOfRequestedResource:(AVAssetResourceLoadingRequest *)request
{
  (void)loader;
  if (![[[request request] URL] isEqual:[NSURL URLWithString:@"helm-podcast://memory/episode"]])
    return NO;
  AVAssetResourceLoadingContentInformationRequest *info = [request contentInformationRequest];
  [info setContentType:type_];
  [info setContentLength:(long long)length_];
  [info setByteRangeAccessSupported:YES];
  AVAssetResourceLoadingDataRequest *bytes = [request dataRequest];
  if (bytes) {
    long long requested = [bytes requestedOffset], current = [bytes currentOffset];
    long long at = current > requested ? current : requested;
    NSInteger count = [bytes requestedLength];
    if (requested < 0 || at > (long long)length_ || count < 0) return NO;
    long long left = (long long)length_ - at;
    BOOL all = [bytes respondsToSelector:@selector(requestsAllDataToEndOfResource)] &&
        [(id<RFMemoryLoadRuntime>)bytes requestsAllDataToEndOfResource];
    long long remaining = count - (at - requested);
    if (!all && remaining < left) left = remaining;
    if (left > 0) {
      /* AVFoundation can retain a response buffer past detach. Keep its
       * backing lease alive until the last NSData view is done. MRC does
       * not retain a __block object when copying the deallocator. */
      __block RFLocalResolution *owner = [local_ retain];
      NSData *data = [[NSData alloc] initWithBytesNoCopy:(void *)(owner->lease.memory + at)
          length:(NSUInteger)left deallocator:^(void *unused, NSUInteger length) {
        (void)unused; (void)length;
        [owner release];
        owner = nil;
      }];
      if (!data) { [owner release]; return NO; }
      [bytes respondWithData:data];
      [data release];
    }
  }
  [request finishLoading];
  return YES;
}
- (void)dealloc
{
  [type_ release];
  [local_ release];
  [super dealloc];
}
@end

static AVURLAsset *local_asset(NSURL *url, RFMemoryAudio *memory, BOOL precise)
{
  AVURLAsset *asset = [AVURLAsset URLAssetWithURL:url options:@{
    AVURLAssetReferenceRestrictionsKey: @(AVAssetReferenceRestrictionForbidAll),
    AVURLAssetPreferPreciseDurationAndTimingKey: @(precise)
  }];
  if (memory) [[asset resourceLoader] setDelegate:memory queue:dispatch_get_main_queue()];
  return asset;
}

static void detach_memory_loader(AVURLAsset *asset)
{
  [[asset resourceLoader] setDelegate:nil queue:NULL];
}
#pragma clang diagnostic pop
// @relation(RF-SW-HELM-POD-002, RF-SW-HELM-POD-003, scope=range_end)

typedef enum { Resolving, Preparing, InitialSeek, Ready, Terminal } RFLoadPhase;
typedef enum { NoCommand, Playing, Pausing, Seeking, Rating } RFPendingControl;

@interface RDLPDownloadedPlayerViewController () <AVAudioPlayerDelegate>
@end

@implementation RDLPDownloadedPlayerViewController {
  uint64_t loadID_, serial_;
  RFMediaCopy copy_;
  NSString *profile_;
  RFIOSMediaFiles files_;
  RFMediaPlayerEventFn event_;
  void *context_;
  RFLocalResolution *local_;
  RFMemoryAudio *memory_;
  AVAudioPlayer *legacyAudio_;
  AVPlayerItem *item_;
  AVPlayer *player_;
  NSTimer *timer_;
  RFLoadPhase phase_;
  RFPendingControl pending_;
  BOOL activeAudio_, interrupted_, wantsPlay_, podcast_, reservation_;
  RFIOSMediaProbe probe_;
  int64_t initial_, seekTarget_, anchor_, endAnchor_;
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
    podcast_ = !strcmp(copy->item.scope, "podcast");
    endAnchor_ = -1;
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
  if (legacyAudio_) return rf_ios_media_ms([legacyAudio_ currentTime]);
  return item_ ? rf_ios_media_ms(CMTimeGetSeconds([item_ currentTime])) : -1;
}
- (int64_t)duration
{
  if (legacyAudio_) return rf_ios_media_ms([legacyAudio_ duration]);
  return item_ ? rf_ios_media_ms(CMTimeGetSeconds([item_ duration])) : -1;
}

- (float)playingRate
{
  if (legacyAudio_) return [legacyAudio_ isPlaying] ? [legacyAudio_ rate] : 0;
  return [player_ rate];
}

- (BOOL)setRunning:(BOOL)play
{
  if (!play) {
    [legacyAudio_ pause];
    [player_ pause];
  } else if (legacyAudio_) {
    return [legacyAudio_ play];
  } else {
    [player_ setRate:selectedRate_];
  }
  return YES;
}

- (RFMediaPlayerEvent)event:(RFMediaEventKind)kind serial:(uint64_t)serial
{
  float actualRate = [self playingRate];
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

- (void)cancelProbe
{
  if (probe_ == RF_IOS_MEDIA_PROBE_ARMED)
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(sample:) object:nil];
  probe_ = RF_IOS_MEDIA_PROBE_IDLE;
}

- (void)stopTimer
{
  [self cancelProbe];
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
  /* AVAudioPlayer can reset currentTime at EOF. Only its successful end
   * delegate callback permits us to substitute the decoded duration. */
  if (legacyAudio_ && kind == RF_MEDIA_ENDED) value.position_ms = value.duration_ms;
  phase_ = Terminal;
  wantsPlay_ = NO;
  [self stopTimer];
  [self setRunning:NO];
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
    if (local->result == RF_MEDIA_OK && podcast_ && !strcmp(copy_.mime, "audio/mpeg") &&
        !memory_playback_available()) inspect_legacy_mp3(local, copy_.bytes);
    [self performSelectorOnMainThread:@selector(resolved:) withObject:local
                        waitUntilDone:NO modes:@[NSRunLoopCommonModes]];
    [local release];
  }
  [pool drain];
}

// @relation(RF-SW-MEDIA-HELM-022, scope=range_start, role=Implementation)
- (void)startSampling
{
  deadline_ = CACurrentMediaTime() + 20;
  timer_ = [[NSTimer alloc] initWithFireDate:[NSDate dateWithTimeIntervalSinceNow:0.1]
                                  interval:0.1 target:self selector:@selector(sample:)
                                  userInfo:nil repeats:YES];
  [[NSRunLoop mainRunLoop] addTimer:timer_ forMode:NSRunLoopCommonModes];
}

- (void)probeSoonAllowingProgress:(BOOL)needsProgress
{
  [self cancelProbe];
  if (!timer_) return;
  NSTimeInterval delay = rf_ios_media_probe_delay([[timer_ fireDate] timeIntervalSinceNow],
                                                  needsProgress);
  if (delay < 0.) return;
  /* Defer until the session has recorded the accepted serial. Keep the
   * regular timer's fire date in case the engine hasn't settled yet. */
  probe_ = RF_IOS_MEDIA_PROBE_ARMED;
  [self performSelector:@selector(sample:) withObject:nil afterDelay:delay
                inModes:@[NSRunLoopCommonModes]];
}

- (void)uiDidYield
{
  if (rf_ios_media_take_probe(&probe_, RF_IOS_MEDIA_PROBE_AFTER_UI))
    [self probeSoonAllowingProgress:NO];
}

- (void)prepareOnQueue:(NSOperationQueue *)queue
{
  [self startSampling];
  NSInvocationOperation *op = [[NSInvocationOperation alloc] initWithTarget:self
                                                  selector:@selector(resolve:) object:nil];
  [queue addOperation:op];
  [op release];
}

// @relation(RF-SW-HELM-POD-002, RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
- (RFMediaResult)openLegacy:(RFLocalResolution *)local bytes:(const unsigned char *)bytes
                   skipping:(size_t)offset
{
  CFDataRef data = new_memory_data(local, bytes + offset, (CFIndex)(copy_.bytes - offset));
  if (!data) return RF_MEDIA_NOMEM;
  legacyAudio_ = [[AVAudioPlayer alloc] initWithData:(NSData *)data error:NULL];
  CFRelease(data);
  if (!legacyAudio_ || [self duration] <= 0) {
    [legacyAudio_ release]; legacyAudio_ = nil;
    return RF_MEDIA_CORRUPT;
  }
  /* Configure speed before the engine is prepared. The shared session
   * alone decides when to activate and play. */
  [legacyAudio_ setEnableRate:YES];
  [legacyAudio_ setDelegate:self];
  return RF_MEDIA_OK;
}

// @relation(RF-SW-HELM-POD-002, RF-SW-HELM-POD-003, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-014, scope=range_start, role=Implementation)
- (void)reserveOnQueue:(NSOperationQueue *)queue
{
  reservation_ = YES;
  [self prepareOnQueue:queue];
}

- (BOOL)canReserve
{
  return podcast_ && activeAudio_ && wantsPlay_ && [self playingRate] > 0 &&
      !memory_playback_available();
}

- (BOOL)matchesReservation:(const RFMediaCopy *)copy
{
  return reservation_ && copy_.bytes == copy->bytes &&
      !strcmp(copy_.item.scope, copy->item.scope) && !strcmp(copy_.item.id, copy->item.id) &&
      !strcmp(copy_.representation.scope, copy->representation.scope) &&
      !strcmp(copy_.representation.id, copy->representation.id) &&
      !strcmp(copy_.revision, copy->revision) && !strcmp(copy_.mime, copy->mime);
}

- (BOOL)hasPreparedReservation
{
  return reservation_ && phase_ == Ready;
}

- (void)observeAudioInterruptions
{
  NSString *name = interruption_name();
  if (name) [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(interruption:)
                       name:name object:[AVAudioSession sharedInstance]];
}

- (void)claimReservation:(uint64_t)loadID start:(int64_t)start
{
  reservation_ = NO;
  loadID_ = loadID;
  initial_ = start;
  /* Seek to the current authoritative resume point, then emit normal
   * deferred READY. Only an explicit PLAY command may run the decoder. */
  phase_ = Preparing;
  [self observeAudioInterruptions];
  [self startSampling];
  [self probeSoonAllowingProgress:NO];
}

- (void)resolved:(RFLocalResolution *)local
{
  if (!event_ || phase_ != Resolving) return;
  if (local->result != RF_MEDIA_OK) {
    [self finish:RF_MEDIA_FAILED error:(local->result < 0 ? local->result : RF_MEDIA_IO) serial:0];
    return;
  }
  NSURL *url = nil;
  if (podcast_ && !local->lease.path && local->lease.memory &&
      !strcmp(copy_.representation.scope, "podcast-stream")) {
    NSString *type = memory_audio_type(copy_.mime);
    if (!type || !copy_.bytes || copy_.bytes > RF_PODCAST_STREAM_MAX) {
      [self finish:RF_MEDIA_FAILED error:RF_MEDIA_UNSUPPORTED serial:0];
      return;
    }
    if (memory_playback_available()) {
      memory_ = [[RFMemoryAudio alloc] initWithLocal:local length:(NSUInteger)copy_.bytes type:type];
      if (!memory_) {
        [self finish:RF_MEDIA_FAILED error:RF_MEDIA_NOMEM serial:0];
        return;
      }
      url = [NSURL URLWithString:@"helm-podcast://memory/episode"];
    } else {
      size_t offset = !strcmp(copy_.mime, "audio/mpeg") ?
        rf_ios_mp3_legacy_offset(local->lease.memory, (size_t)copy_.bytes) : 0;
      RFMediaResult result = [self openLegacy:local bytes:local->lease.memory skipping:offset];
      if (result != RF_MEDIA_OK) {
        [self finish:RF_MEDIA_FAILED error:result serial:0];
        return;
      }
    }
  } else {
    if (local->legacyFile)
      (void)[self openLegacy:local bytes:[local->legacyFile bytes] skipping:local->legacyOffset];
    if (!legacyAudio_) url = lease_url(local);
  }
  if (reservation_) {
    if (!legacyAudio_ && url) {
      legacyAudio_ = [[AVAudioPlayer alloc] initWithContentsOfURL:url error:NULL];
      [legacyAudio_ setEnableRate:YES];
      [legacyAudio_ setDelegate:self];
    }
    /* Legacy iOS can refuse to allocate a new output after the active
     * episode ends under lock. Prepare the engine now, without playing. */
    if (legacyAudio_ && [self duration] > 0 && [legacyAudio_ prepareToPlay]) {
      local_ = [local retain];
      phase_ = Ready;
      [self stopTimer];
    } else {
      [self finish:RF_MEDIA_FAILED error:RF_MEDIA_IO serial:0];
      [legacyAudio_ setDelegate:nil];
      [legacyAudio_ release]; legacyAudio_ = nil;
    }
    return;
  }
  if (!url && !legacyAudio_) {
    [self finish:RF_MEDIA_FAILED error:RF_MEDIA_CORRUPT serial:0];
    return;
  }
  local_ = [local retain];
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  if (url) {
    /* Legacy AVPlayerItem can underestimate MP3 duration and clamp valid
     * seeks. Ask the local decoder for an accurate timeline, not RSS time. */
    BOOL precise = podcast_ && [url isFileURL] && !strcmp(copy_.mime, "audio/mpeg");
    AVURLAsset *asset = local_asset(url, memory_, precise);
    item_ = asset ? [[AVPlayerItem alloc] initWithAsset:asset] : nil;
    player_ = item_ ? [[AVPlayer alloc] initWithPlayerItem:item_] : nil;
    if (!player_ || !item_) {
      [self finish:RF_MEDIA_FAILED error:RF_MEDIA_NOMEM serial:0];
      return;
    }
    if (podcast_) podcast_time_pitch(item_);
    [player_ setActionAtItemEnd:AVPlayerActionAtItemEndPause];
    [center addObserver:self selector:@selector(itemNotification:)
                   name:AVPlayerItemDidPlayToEndTimeNotification object:item_];
    [center addObserver:self selector:@selector(itemNotification:)
                   name:AVPlayerItemFailedToPlayToEndTimeNotification object:item_];
  }
  [self observeAudioInterruptions];
  phase_ = Preparing;
  deadline_ = CACurrentMediaTime() + 20;
  [self probeSoonAllowingProgress:NO];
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
  [self confirmEndAt:[self position]];
}

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
- (void)audioPlayerDidFinishPlaying:(AVAudioPlayer *)audio successfully:(BOOL)success
{
  enqueue_main(self, success ? @selector(deliverLegacyEnd:) : @selector(deliverLegacyFailure:), audio);
}

- (void)audioPlayerDecodeErrorDidOccur:(AVAudioPlayer *)audio error:(NSError *)error
{
  (void)error;
  enqueue_main(self, @selector(deliverLegacyFailure:), audio);
}

- (void)deliverLegacyFailure:(AVAudioPlayer *)audio
{
  if (audio == legacyAudio_) [self finish:RF_MEDIA_FAILED error:RF_MEDIA_IO serial:serial_];
}

- (void)deliverLegacyEnd:(AVAudioPlayer *)audio
{
  /* A queued end cannot complete an item that has since resumed playing. */
  if (audio == legacyAudio_ && ![audio isPlaying]) [self confirmEndAt:[self duration]];
}

- (void)confirmEndAt:(int64_t)position
{
  if (!event_ || phase_ != Ready || !wantsPlay_ || pending_ == Seeking || interrupted_) return;
  if (podcast_ && !rf_ios_podcast_advanced(endAnchor_, position)) return;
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
// @relation(RF-SW-HELM-POD-003, scope=range_end)

- (void)beginSeek:(int64_t)target
{
  int64_t duration = [self duration];
  BOOL atEnd = duration >= 0 && target >= duration;
  seekTarget_ = atEnd ? duration : target;
  deadline_ = CACurrentMediaTime() + 10;
  if (rf_ios_media_seek_reached([self position], seekTarget_)) return;
  /* Acknowledge only after the paused engine reports the target time. */
  if (legacyAudio_) {
    [legacyAudio_ setCurrentTime:atEnd ? [legacyAudio_ duration] : target / 1000.0];
  } else {
    CMTime time = atEnd ? [item_ duration] : CMTimeMake(target, 1000);
    [item_ seekToTime:time toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero];
  }
}

- (BOOL)seekReached:(int64_t)position
{
  if (rf_ios_media_seek_reached(position, seekTarget_)) return YES;
  /* AVAudioPlayer can round either way to an MP3 packet (up to 72 ms
   * at 8 kHz). Publish the actual sample and keep start and EOF strict. */
  return legacyAudio_ && !strcmp(copy_.mime, "audio/mpeg") &&
    seekTarget_ > 0 && seekTarget_ < [self duration] && position >= 0 &&
    llabs(position - seekTarget_) <= 72;
}

- (void)sample:(NSTimer *)timer
{
  if (timer) [self cancelProbe]; /* The watchdog won the race. */
  else if (!rf_ios_media_take_probe(&probe_, RF_IOS_MEDIA_PROBE_ARMED)) return;
  if (!event_ || phase_ == Terminal) return;
  if ([self failed]) {
    [self finish:RF_MEDIA_FAILED error:RF_MEDIA_IO serial:serial_];
    return;
  }
  CFTimeInterval now = CACurrentMediaTime();
  if (phase_ == Preparing && (legacyAudio_ || [item_ status] == AVPlayerItemStatusReadyToPlay)) {
    phase_ = InitialSeek;
    [self beginSeek:initial_];
  }
  int64_t position = [self position];
  if (phase_ == InitialSeek && [self seekReached:position]) {
    phase_ = Ready;
    [self emit:[self event:RF_MEDIA_READY serial:0]];
    return;
  }
  if (phase_ != Ready) {
    if (now >= deadline_) [self finish:RF_MEDIA_FAILED error:RF_MEDIA_IO serial:0];
    return;
  }

  RFMediaEventKind kind = RF_MEDIA_POSITION;
  float actualRate = [self playingRate];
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
    if (![self seekReached:position]) goto waiting;
    /* At EOF AVAudioPlayer can wrap on play; leave it paused so the
     * session can handle a seek to the end without completing the episode. */
    if (wantsPlay_ && !interrupted_ && (!legacyAudio_ || seekTarget_ < [self duration]) &&
        ![self setRunning:YES]) {
      [self finish:RF_MEDIA_FAILED error:RF_MEDIA_IO serial:serial_];
      return;
    }
    break;
  case Rating:
    if (wantsPlay_ && actualRate != selectedRate_) goto waiting;
    break;
  case NoCommand:
    if (legacyAudio_ && wantsPlay_ && !actualRate) return; /* await end/interruption callback */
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

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
- (BOOL)activateAudio:(RFIOSMediaAudioLifetime *)lifetime
{
  AVAudioSession *audio = [AVAudioSession sharedInstance];
#ifdef RF_BENCH_PLAYERS
  /* Play the silent fixture without interrupting other apps' audio. */
  if (![audio setCategory:AVAudioSessionCategoryAmbient error:NULL]) return NO;
#else
  if (![audio setCategory:AVAudioSessionCategoryPlayback error:NULL]) return NO;
#endif
  if (!interruption_name()) [audio performSelector:@selector(setDelegate:) withObject:self];
  if (![audio setActive:YES error:NULL]) {
    if (!interruption_name()) [audio performSelector:@selector(setDelegate:) withObject:nil];
    return NO;
  }
  activeAudio_ = YES;
  rf_ios_media_audio_acquired(lifetime);
  return YES;
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)

- (RFMediaResult)control:(const RFMediaCommand *)command serial:(uint64_t)serial
                   audio:(RFIOSMediaAudioLifetime *)audio
{
  if (phase_ != Ready) return RF_MEDIA_BUSY;
  if (pending_ != NoCommand && command->kind != RF_MEDIA_PAUSE) return RF_MEDIA_BUSY;
  switch (command->kind) {
  case RF_MEDIA_PLAY:
    if (interrupted_) return RF_MEDIA_BUSY;
    anchor_ = [self position];
    if (anchor_ < 0) return RF_MEDIA_BUSY;
    if (legacyAudio_ && anchor_ >= [self duration]) return RF_MEDIA_BUSY;
    if (![self activateAudio:audio] || ![self setRunning:YES]) return RF_MEDIA_IO;
    endAnchor_ = anchor_;
    wantsPlay_ = YES;
    pending_ = Playing;
    break;
  case RF_MEDIA_PAUSE:
    wantsPlay_ = NO;
    if (pending_ == Seeking) [item_ cancelPendingSeeks];
    pending_ = Pausing;
    [self setRunning:NO];
    break;
  case RF_MEDIA_SEEK:
    if (command->position_ms < 0) return RF_MEDIA_INVALID;
    pending_ = Seeking;
    [self setRunning:NO];
    [self beginSeek:command->position_ms];
    endAnchor_ = seekTarget_;
    break;
  case RF_MEDIA_RATE: {
    if (!isfinite(command->rate) || command->rate < FLT_MIN || command->rate > FLT_MAX)
      return RF_MEDIA_INVALID;
    float rate = (float)command->rate;
    if (podcast_ && (command->rate < 0.5 || command->rate > 3)) return RF_MEDIA_INVALID;
    if (legacyAudio_) {
      /* AVAudioPlayer documents 0.5–2x, not the full AVPlayer pitch range.
       * Do not acknowledge a speed the decoder rejected or clamped. */
      if (command->rate > 2) return RF_MEDIA_UNSUPPORTED;
      [legacyAudio_ setRate:rate];
      if ([legacyAudio_ rate] != rate) {
        [legacyAudio_ setRate:selectedRate_];
        return RF_MEDIA_UNSUPPORTED;
      }
    } else if (!podcast_ || ![item_ respondsToSelector:@selector(setAudioTimePitchAlgorithm:)]) {
      if (rate > 1 && ![item_ canPlayFastForward]) return RF_MEDIA_UNSUPPORTED;
      if (rate < 1 && (![item_ respondsToSelector:@selector(canPlaySlowForward)] ||
                       ![(id<RFSlowPlaybackItem>)item_ canPlaySlowForward])) return RF_MEDIA_UNSUPPORTED;
    }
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
    [player_ setRate:selectedRate_]; /* legacyAudio_ already read back above */
    break;
  }
  default: return RF_MEDIA_INVALID;
  }
  serial_ = serial;
  deadline_ = CACurrentMediaTime() + 10;
  if (podcast_ && player_ && pending_ == Pausing) {
    /* AVPlayer's rate read can block while Pause settles. SDL 2.0.3 pumps
     * zero-delay selectors while draining events, so arm the probe only
     * after the UI has had a chance to present the release feedback. */
    [self cancelProbe];
    probe_ = RF_IOS_MEDIA_PROBE_AFTER_UI;
  } else {
    [self probeSoonAllowingProgress:pending_ == Playing];
  }
  return RF_MEDIA_OK;
}

// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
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
    [self cancelProbe];
    wantsPlay_ = NO;
    if (pending_ == Seeking) [item_ cancelPendingSeeks];
    pending_ = NoCommand;
    serial_ = 0;
    [self setRunning:NO];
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
  if (memory_) detach_memory_loader((AVURLAsset *)[item_ asset]);
  [item_ release]; item_ = nil;
  [memory_ release]; memory_ = nil;
  [legacyAudio_ setDelegate:nil];
  [legacyAudio_ stop];
  [legacyAudio_ release]; legacyAudio_ = nil;
  [local_ release]; local_ = nil;
  if (activeAudio_) {
    AVAudioSession *audio = [AVAudioSession sharedInstance];
    if (!interruption_name()) [audio performSelector:@selector(setDelegate:) withObject:nil];
    activeAudio_ = NO;
  }
}
// @relation(RF-SW-HELM-POD-003, scope=range_end)

- (void)dealloc
{
  /* The owner invalidates on the main thread. An outstanding storage task
   * may hold the last retain and finish deallocation on its background lane. */
  [profile_ release];
  [super dealloc];
}
@end
