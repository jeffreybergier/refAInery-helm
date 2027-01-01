#import <Foundation/Foundation.h>
#include "file_handoff.h"
#include "file_stage.h"
#ifdef RF_MAC
#import <AppKit/AppKit.h>
#else
#import <UIKit/UIKit.h>
#include "../iOS/window.h"
#endif

static const char *stage_root(void)
{
  NSArray *paths=NSSearchPathForDirectoriesInDomains(NSCachesDirectory,NSUserDomainMask,YES);
  if (![paths count]) return NULL;
  NSString *path=[[paths objectAtIndex:0] stringByAppendingPathComponent:@"test.refainery.helm.attachments"];
  const char *root=[path fileSystemRepresentation];
  struct stat st;
  if (!root || (mkdir(root,0700) && errno!=EEXIST) || lstat(root,&st) ||
      !S_ISDIR(st.st_mode) || st.st_uid!=geteuid() || (st.st_mode&077)) return NULL;
  return root;
}

void rf_file_cleanup(void)
{
  NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
  /* Launch Services returns before a recipient necessarily reads its file.
   * Leave a grace period even if HELM immediately restarts. */
  rf_stage_prune(stage_root(),time(NULL)-24*60*60);
  [pool drain];
}

#ifndef RF_MAC
/* UIKit does not retain its interaction delegate. Keep exactly one owner
 * until both the UI and any transfer it started have completed. */
@interface RFDocumentOwner : NSObject <UIDocumentInteractionControllerDelegate> {
@public
  UIDocumentInteractionController *document;
  UIViewController *host;
  RFFileStage file;
  BOOL sending,showing;
}
- (void)finishIfIdle;
@end

static RFDocumentOwner *activeDocument;
@implementation RFDocumentOwner
- (UIViewController *)documentInteractionControllerViewControllerForPreview:(UIDocumentInteractionController *)controller
{
  (void)controller;
  return host;
}
- (void)finishIfIdle
{
  if (showing || sending || activeDocument!=self) return;
  [document setDelegate:nil];
  activeDocument=nil;
  [self autorelease];
}
- (void)documentInteractionControllerDidEndPreview:(UIDocumentInteractionController *)controller
{
  (void)controller;
  showing=NO;
  [self finishIfIdle];
}
- (void)documentInteractionControllerDidDismissOpenInMenu:(UIDocumentInteractionController *)controller
{
  (void)controller;
  showing=NO;
  [self performSelector:@selector(finishIfIdle) withObject:nil afterDelay:0];
}
- (void)documentInteractionController:(UIDocumentInteractionController *)controller willBeginSendingToApplication:(NSString *)application
{
  (void)controller; (void)application;
  sending=YES;
}
- (void)documentInteractionController:(UIDocumentInteractionController *)controller didEndSendingToApplication:(NSString *)application
{
  (void)controller; (void)application;
  sending=NO;
  [self finishIfIdle];
}
- (void)dealloc
{
  [document setDelegate:nil];
  [document release];
  [host release];
  rf_stage_remove(&file);
  [super dealloc];
}
@end
#endif

RFFileResult rf_file_present(struct SDL_Window *window,const char *name,const unsigned char *data,
                             size_t n,int x,int y,int width,int height,int confirmed)
{
  (void)confirmed;
#ifdef RF_MAC
  (void)window; (void)x; (void)y; (void)width; (void)height;
#else
  UIView *view=rf_ios_host_view(window);
  UIViewController *root=[[view window] rootViewController];
  if (activeDocument || !root || [root presentedViewController]) return RF_FILE_BUSY;
#endif
  NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
  RFFileStage stage;
  RFFileResult result=RF_FILE_FAILED;
  if (rf_stage_file(&stage,stage_root(),name,data,n)) {
    NSString *path=[[NSFileManager defaultManager] stringWithFileSystemRepresentation:stage.path length:strlen(stage.path)];
    NSURL *url=path ? [NSURL fileURLWithPath:path] : nil;
#ifdef RF_MAC
    if (url && [[NSWorkspace sharedWorkspace] openURL:url]) result=RF_FILE_STARTED;
    else rf_stage_remove(&stage);
#else
    UIDocumentInteractionController *controller=url ? [UIDocumentInteractionController interactionControllerWithURL:url] : nil;
    RFDocumentOwner *owner=controller ? [[RFDocumentOwner alloc] init] : nil;
    if (!owner) rf_stage_remove(&stage);
    else {
      owner->host=[root retain];
      owner->document=[controller retain];
      owner->file=stage;
      owner->showing=YES;
      activeDocument=owner;
      [controller setDelegate:owner];
      CGRect rect=CGRectIntersection([view bounds],CGRectMake(x,y,width,height));
      if (CGRectIsEmpty(rect)) rect=[view bounds];
      if ([controller presentPreviewAnimated:YES] ||
          [controller presentOpenInMenuFromRect:rect inView:view animated:YES]) result=RF_FILE_STARTED;
      else {
        owner->showing=NO;
        [owner finishIfIdle];
        result=RF_FILE_NO_VIEWER;
      }
    }
#endif
  }
  [pool drain];
  return result;
}
