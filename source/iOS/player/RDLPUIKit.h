/* Player-only declarations copied from Retro-DLP's iOS UIKit support. */
#ifndef RF_RDLP_UIKIT_H
#define RF_RDLP_UIKIT_H
#import <UIKit/UIKit.h>

typedef enum {
  RDLPPlayerIconHeadphones, RDLPPlayerIconPrevious, RDLPPlayerIconNext,
  RDLPPlayerIconPlay, RDLPPlayerIconPause, RDLPPlayerIconBack,
  RDLPPlayerIconForward, RDLPPlayerIconVideoSlash
} RDLPPlayerIcon;

@interface RDLPUIKit : NSObject
+ (UIImage *)playerIcon:(RDLPPlayerIcon)icon;
+ (UIImage *)playerIcon:(RDLPPlayerIcon)icon size:(CGFloat)size canvas:(CGFloat)canvas;
+ (void)configurePlayerFullScreenLayout:(UIViewController *)controller;
+ (void)setBorderedStyleForBarButtonItem:(UIBarButtonItem *)item;
+ (void)centerTextInLabel:(UILabel *)label;
+ (void)truncateMiddleInLabel:(UILabel *)label;
+ (BOOL)legacyStatusBarHidden;
+ (void)setLegacyStatusBarHidden:(BOOL)hidden;
@end
#endif
