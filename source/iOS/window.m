#import <UIKit/UIKit.h>
#import <objc/runtime.h>
#include "window.h"
#include <SDL_syswm.h>

const char *rf_ios_wait_for_foreground(void)
{
  /* A VoIP wake can start SDL_main while locked. Service UIKit, but don't
   * start GL or request unlocked credentials until the first foreground. */
  UIApplication *app = [UIApplication sharedApplication];
  if ([app applicationState] == UIApplicationStateBackground) {
    do {
      NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
      [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode
                               beforeDate:[NSDate distantFuture]];
      [pool drain];
    } while ([app applicationState] != UIApplicationStateActive);
  }
  return object_getClassName(app);
}

static UIWindow *native_window(SDL_Window *window)
{
  SDL_SysWMinfo info;
  SDL_VERSION(&info.version);
  if (!window || !SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_UIKIT) return nil;
  return info.info.uikit.window;
}

@protocol RFLegacyFullscreen
- (void)setWantsFullScreenLayout:(BOOL)enabled;
@end

void rf_ios_prepare_view(SDL_Window *window)
{
  /* HELM's native fields own keyboard geometry. SDL's observer otherwise
   * repositions its view and starts text input for someone else's editor. */
  UIViewController *controller = [native_window(window) rootViewController];
  if (!controller) return;
  /* On iOS 5/6 the GL layer can retain its full-screen backing while UIKit
   * insets the SDL view. Use one full-size host for GL and the native editor;
   * rf_ios_view_points accounts for the status bar exactly once. */
  if (![controller respondsToSelector:@selector(topLayoutGuide)] &&
      [controller respondsToSelector:@selector(setWantsFullScreenLayout:)]) {
    [(id<RFLegacyFullscreen>)controller setWantsFullScreenLayout:YES];
    [[controller view] setFrame:[native_window(window) bounds]];
  }
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  [center removeObserver:controller name:UIKeyboardWillShowNotification object:nil];
  [center removeObserver:controller name:UIKeyboardDidShowNotification object:nil];
  [center removeObserver:controller name:UIKeyboardWillHideNotification object:nil];
  [center removeObserver:controller name:UIKeyboardDidHideNotification object:nil];
}

/* Typed dispatch after the runtime selector checks below. The ARMv7
 * toolchain has no compiler runtime for @available. */
@protocol RFStatusAppearance
- (void)setNeedsStatusBarAppearanceUpdate;
- (id<UILayoutSupport>)topLayoutGuide;
@end

/* On iOS 7+ the status bar is transparent. Keep SDL's controller and its
 * entire drawable below it; the parent supplies the matching background. */
@interface RFStatusController : UIViewController {
  BOOL lightBackground_, playerPresented_;
}
- (BOOL)setPlayerPresented:(BOOL)presented;
- (UIStatusBarStyle)preferredStatusBarStyle NS_AVAILABLE_IOS(7_0);
- (void)applyTheme:(const RFTheme *)theme;
@end

@implementation RFStatusController
- (BOOL)prefersStatusBarHidden { return playerPresented_; }

- (BOOL)setPlayerPresented:(BOOL)presented
{
  if (playerPresented_ == presented) return NO;
  playerPresented_ = presented;
  [(id<RFStatusAppearance>)self setNeedsStatusBarAppearanceUpdate];
  [[self view] setNeedsLayout];
  [[self view] layoutIfNeeded];
  return YES;
}

- (UIStatusBarStyle)preferredStatusBarStyle
{
  if (!lightBackground_) return UIStatusBarStyleLightContent;
  /* The 8.4 SDK predates UIStatusBarStyleDarkContent (3). Default is
   * dark on iOS 7–12, but can follow system appearance from iOS 13. */
  return [[[UIDevice currentDevice] systemVersion] integerValue] >= 13
    ? (UIStatusBarStyle)3 : UIStatusBarStyleDefault;
}

- (void)applyTheme:(const RFTheme *)theme
{
  SDL_Color c = theme->soot;
  [[self view] setBackgroundColor:[UIColor colorWithRed:c.r/255.0f green:c.g/255.0f
                                                  blue:c.b/255.0f alpha:1]];
  lightBackground_ = theme == &rf_cleanroom;
  [(id<RFStatusAppearance>)self setNeedsStatusBarAppearanceUpdate];
}

- (void)viewDidLayoutSubviews
{
  [super viewDidLayoutSubviews];
  UIViewController *content = [[self childViewControllers] lastObject];
  CGRect bounds = [[self view] bounds];
  CGFloat top = playerPresented_ ? 0 : [[(id<RFStatusAppearance>)self topLayoutGuide] length];
  [[content view] setFrame:UIEdgeInsetsInsetRect(bounds, UIEdgeInsetsMake(top,0,0,0))];
}

- (NSUInteger)supportedInterfaceOrientations
{
  return [[[self childViewControllers] lastObject] supportedInterfaceOrientations];
}
@end

int rf_ios_window_player(SDL_Window *window, int presented)
{
  UIViewController *root = [native_window(window) rootViewController];
  if ([root isKindOfClass:[RFStatusController class]])
    return [(RFStatusController *)root setPlayerPresented:presented != 0];
  if (!root || [root respondsToSelector:@selector(setNeedsStatusBarAppearanceUpdate)]) return 0;

  /* On iOS 5/6 the status bar belongs to the process, not the controller. */
  static BOOL ownsBar, savedHidden;
  if (ownsBar == (presented != 0)) return 0;
  UIApplication *app = [UIApplication sharedApplication];
  if (presented) savedHidden = [app isStatusBarHidden];
  ownsBar = presented != 0;
  [app setStatusBarHidden:ownsBar || savedHidden withAnimation:UIStatusBarAnimationNone];
  return 1;
}

void rf_ios_window_theme(SDL_Window *window, const RFTheme *theme)
{
  if (!theme) rf_ios_window_player(window, 0);
  UIWindow *native = native_window(window);
  UIViewController *root = [native rootViewController];
  /* Older UIKit already excludes its opaque black bar from the app frame. */
  if (![root respondsToSelector:@selector(setNeedsStatusBarAppearanceUpdate)] ||
      ![root respondsToSelector:@selector(topLayoutGuide)]) return;
  RFStatusController *bar = [root isKindOfClass:[RFStatusController class]]
    ? (RFStatusController *)root : nil;
  if (!theme) {
    if (!bar) return;
    /* Return the original root to SDL before its GL context is torn down. */
    UIViewController *content = [[[bar childViewControllers] lastObject] retain];
    [content willMoveToParentViewController:nil];
    [[content view] removeFromSuperview];
    [content removeFromParentViewController];
    [native setRootViewController:content];
    [content release];
  } else if (bar) {
    [bar applyTheme:theme];
  } else {
    bar = [[RFStatusController alloc] init];
    [root retain];
    [native setRootViewController:nil];
    [bar addChildViewController:root];
    [bar applyTheme:theme];
    [[bar view] addSubview:[root view]];
    [root didMoveToParentViewController:bar];
    [native setRootViewController:bar];
    [[bar view] layoutIfNeeded];
    [root release];
    [bar release];
  }
}

UIView *rf_ios_host_view(SDL_Window *window)
{
  UIViewController *root = [native_window(window) rootViewController];
  if ([root isKindOfClass:[RFStatusController class]])
    root = [[root childViewControllers] lastObject];
  return [root view];
}

/* Measure UIKit's actual content bounds in points, not the Retina drawable. */
int rf_ios_view_points(SDL_Window *window, int *width, int *height)
{
  UIView *host = rf_ios_host_view(window);
  if (!host || CGRectIsEmpty([host bounds])) return 0;
  *width = (int)CGRectGetWidth([host bounds]);
  *height = (int)CGRectGetHeight([host bounds]);
  UIWindow *native = [host window];
  if (!native || [[native rootViewController] isKindOfClass:[RFStatusController class]]) return 0;
  if ([[UIApplication sharedApplication] isStatusBarHidden]) return 0;
  CGRect bar = [[UIApplication sharedApplication] statusBarFrame];
  CGRect local = [host convertRect:[native convertRect:bar fromWindow:nil] fromView:native];
  CGRect overlap = CGRectIntersection([host bounds], local);
  return CGRectIsEmpty(overlap) ? 0 : (int)CGRectGetHeight(overlap);
}
