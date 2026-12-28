/* Player-only UIKit support copied from Retro-DLP's RDLPUIKit.m. Used by
 * the imported chrome tests, not by HELM's SDL playback adapter. */
#import "../RDLPUIKit.h"
#import <AIFontAwesome.h>
#include <math.h>

/* Keep raster pixels and UIImage.scale tied to the same display scale.
   AIFontAwesome also accepts zero for this, but the cache needs the resolved
   value so images created at another screen scale cannot be reused. */
static CGFloat RDLPMainScreenScale(void) {
  CGFloat scale=[[UIScreen mainScreen] scale];
  return isfinite(scale) && scale>=1.0?scale:1.0;
}
/* Preserve the glyph color for iOS 5/6, where template rendering is unavailable.
   The selector guard keeps explicit iOS 7 template mode safe on those systems. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunguarded-availability"
static UIImage *RDLPFontAwesomeImageWithOffset(AIFontAwesomeIcon icon,CGFloat size,CGFloat canvas,CGFloat scale,UIColor *color,CGFloat verticalOffset) {
  UIImage *image=[AIFontAwesome imageForIcon:icon style:AIFontAwesomeStyleSolid
    iconSize:size canvasSize:canvas color:color scale:scale];
  if(image && verticalOffset!=0) {
    UIGraphicsBeginImageContextWithOptions([image size],NO,[image scale]);
    [image drawAtPoint:CGPointMake(0,verticalOffset)];
    image=UIGraphicsGetImageFromCurrentImageContext();
    UIGraphicsEndImageContext();
  }
  if([image respondsToSelector:@selector(imageWithRenderingMode:)])
    image=[image imageWithRenderingMode:UIImageRenderingModeAlwaysTemplate];
  return image;
}
#pragma clang diagnostic pop
static UIImage *RDLPFontAwesomeImage(AIFontAwesomeIcon icon,CGFloat size,CGFloat canvas,CGFloat scale,UIColor *color) {
  return RDLPFontAwesomeImageWithOffset(icon,size,canvas,scale,color,0);
}
@implementation RDLPUIKit
+ (void)configurePlayerFullScreenLayout:(UIViewController *)controller
{
  /* iOS 5/6 use this flag; iOS 7+ extend content beneath translucent bars. */
  if([controller respondsToSelector:@selector(setWantsFullScreenLayout:)])
    [controller setValue:[NSNumber numberWithBool:YES] forKey:@"wantsFullScreenLayout"];
}
+ (void)setBorderedStyleForBarButtonItem:(UIBarButtonItem *)item
{
  [item setStyle:UIBarButtonItemStyleBordered];
}
+ (void)centerTextInLabel:(UILabel *)label
{
  /* Center is 1 in both the iOS 5 and iOS 6 alignment enums. */
  [label setTextAlignment:(__typeof__([label textAlignment]))1];
}
+ (void)truncateMiddleInLabel:(UILabel *)label
{
  /* Middle truncation is 5 in both the iOS 5 and iOS 6 line-break enums. */
  [label setLineBreakMode:(__typeof__([label lineBreakMode]))5];
}
+ (BOOL)legacyStatusBarHidden
{
  return [[UIApplication sharedApplication] isStatusBarHidden];
}
+ (void)setLegacyStatusBarHidden:(BOOL)hidden
{
  [[UIApplication sharedApplication] setStatusBarHidden:hidden withAnimation:UIStatusBarAnimationNone];
}
+ (UIImage *)playerIcon:(RDLPPlayerIcon)icon
{ return [self playerIcon:icon size:20 canvas:26]; }

+ (UIImage *)playerIcon:(RDLPPlayerIcon)icon size:(CGFloat)size canvas:(CGFloat)canvas
{
  static const AIFontAwesomeIcon glyphs[]={AIFAHeadphones,AIFABackwardFast,AIFAForwardFast,
    AIFAPlay,AIFAPause,AIFARotateLeft,AIFARotateRight,AIFAVideoSlash};
  if((NSUInteger)icon>=sizeof(glyphs)/sizeof(glyphs[0])) return nil;
  /* Transport state refreshes frequently; render each glyph once per scale. */
  static NSMutableDictionary *images=nil;
  if(!images) images=[[NSMutableDictionary alloc] init];
  CGFloat scale=RDLPMainScreenScale();
  NSArray *key=[NSArray arrayWithObjects:[NSNumber numberWithUnsignedInteger:(NSUInteger)icon],[NSNumber numberWithDouble:scale],
    [NSNumber numberWithDouble:size],[NSNumber numberWithDouble:canvas],nil];
  UIImage *image=[images objectForKey:key];
  if(!image) {
    image=RDLPFontAwesomeImage(glyphs[icon],size,canvas,scale,[UIColor whiteColor]);
    if(image) [images setObject:image forKey:key];
  }
  return image;
}

@end
