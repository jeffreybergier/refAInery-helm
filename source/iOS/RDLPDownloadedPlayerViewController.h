/* HELM fork of the downloaded player owner. The shared RFMediaSession is
 * now the owner of queue, transport intention and viewing policy. */
#import <AVFoundation/AVFoundation.h>
#include "media_platform.h"
#include "media_audio_lifetime.h"

@interface RDLPDownloadedPlayerViewController : NSObject
/* Main thread. Callback/context borrowed until invalidate. */
- (id)initWithLoadID:(uint64_t)loadID copy:(const RFMediaCopy *)copy
             start:(int64_t)start profile:(NSString *)profile
             files:(const RFIOSMediaFiles *)files event:(RFMediaPlayerEventFn)event
           context:(void *)context;
- (void)prepareOnQueue:(NSOperationQueue *)queue;
- (void)invalidate;
- (uint64_t)loadID;
- (AVPlayer *)player;
- (RFMediaResult)control:(const RFMediaCommand *)command serial:(uint64_t)serial
                   audio:(RFIOSMediaAudioLifetime *)audio;
@end
