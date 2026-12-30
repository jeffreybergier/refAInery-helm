#import <UIKit/UIKit.h>
#include <float.h>
#include "background.h"

/* UIKit owns the execution budget. The existing workers run independently
 * of the SDL event loop; a wake must not force rendering or a full resync. */
@interface RFBackgroundSession : NSObject {
  UIBackgroundTaskIdentifier task_;
  BOOL registered_, stopped_;
}
- (void)start;
- (void)stop;
@end

@implementation RFBackgroundSession
- (void)endTask
{
  if (task_ == UIBackgroundTaskInvalid) return;
  UIBackgroundTaskIdentifier previous = task_;
  task_ = UIBackgroundTaskInvalid;
  [[UIApplication sharedApplication] endBackgroundTask:previous];
  NSLog(@"HELM background: ended %lu", (unsigned long)previous);
}

- (void)beginTask
{
  UIApplication *app = [UIApplication sharedApplication];
  if (stopped_ || task_ != UIBackgroundTaskInvalid ||
      [app applicationState] != UIApplicationStateBackground) return;
  __block UIBackgroundTaskIdentifier request = UIBackgroundTaskInvalid;
  request = [app beginBackgroundTaskWithExpirationHandler:^{
    /* Never renew here: a new assertion shares the exhausted budget. */
    if (request != task_) return;
    NSLog(@"HELM background: expired");
    [self endTask];
  }];
  task_ = request;
  if (task_ == UIBackgroundTaskInvalid) {
    NSLog(@"HELM background: denied");
    return;
  }
  /* During a keep-alive callback UIKit can report DBL_MAX, not a grant
   * of unlimited execution. */
  NSTimeInterval remaining = [app backgroundTimeRemaining];
  if (remaining == DBL_MAX)
    NSLog(@"HELM background: began %lu, budget unspecified", (unsigned long)task_);
  else
    NSLog(@"HELM background: began %lu, %.0fs remaining", (unsigned long)task_, remaining);
}

- (void)wake
{
  if (stopped_) return;
  NSLog(@"HELM background: keep-alive wake");
  [self beginTask];
}

- (void)enteredBackground:(NSNotification *)note
{
  (void)note;
  [self beginTask];
}

- (void)leavingBackground:(NSNotification *)note
{
  (void)note;
  [self endTask];
}

- (void)start
{
  task_ = UIBackgroundTaskInvalid;
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  [center addObserver:self selector:@selector(enteredBackground:)
                 name:UIApplicationDidEnterBackgroundNotification object:nil];
  [center addObserver:self selector:@selector(leavingBackground:)
                 name:UIApplicationWillEnterForegroundNotification object:nil];
  [center addObserver:self selector:@selector(leavingBackground:)
                 name:UIApplicationWillTerminateNotification object:nil];
  UIApplication *app = [UIApplication sharedApplication];
  if ([app respondsToSelector:@selector(setKeepAliveTimeout:handler:)]) {
    @try {
      registered_ = [app setKeepAliveTimeout:600.0 handler:^{
        [self performSelectorOnMainThread:@selector(wake) withObject:nil waitUntilDone:NO];
      }];
    } @catch (NSException *exception) {
      NSLog(@"HELM background: keep-alive unavailable (%@)", [exception name]);
    }
  }
  NSLog(@"HELM background: keep-alive registered=%d", registered_);
  [self beginTask];
}

- (void)stop
{
  stopped_ = YES;
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  if (registered_) [[UIApplication sharedApplication] clearKeepAliveTimeout];
  [self endTask];
}
@end

static RFBackgroundSession *session;

void rf_ios_background_start(void)
{
  if (session) return;
  session = [[RFBackgroundSession alloc] init];
  [session start];
}

void rf_ios_background_stop(void)
{
  [session stop];
  [session release];
  session = nil;
}
