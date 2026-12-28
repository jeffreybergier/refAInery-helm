/* AVPlayerLayer presentation shared by the imported chrome and HELM's
 * SDL-controlled surface. Detaching video never pauses the AVPlayer. */
#ifndef RDLP_PLAYER_VIDEO_LAYER_H
#define RDLP_PLAYER_VIDEO_LAYER_H
#import <AVFoundation/AVFoundation.h>
#import <QuartzCore/QuartzCore.h>

static inline void RDLPPlaceVideoLayer(AVPlayerLayer *layer, CGRect bounds,
                                       NSString *gravity, AVPlayer *player)
{
  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  [layer setFrame:bounds];
  [layer setVideoGravity:gravity];
  if ([layer player] != player) [layer setPlayer:player];
  [CATransaction commit];
}

static inline void RDLPDetachVideoLayer(AVPlayerLayer *layer)
{
  [layer setPlayer:nil];
  [layer removeFromSuperlayer];
}
#endif
