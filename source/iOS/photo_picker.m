#import <UIKit/UIKit.h>
#import <ImageIO/ImageIO.h>
#import <AssetsLibrary/AssetsLibrary.h>
#include "window.h"
#include "photo_input.h"

/* The two UIKit delegates are non-owning. Keep the selection alive from
 * presentation through the background import and main-thread handoff. */
@interface RFPhotoPicker : NSObject <UIImagePickerControllerDelegate,UINavigationControllerDelegate,UIDocumentPickerDelegate> {
@public
  unsigned token;
  BOOL started,imported;
  NSURL *url;
  UIImage *image;
  NSData *bytes;
  void *pixels;
  int width,height,result;
}
- (void)finish;
- (void)prepare;
@end
static RFPhotoPicker *currentPicker;

/* During a full-screen UIKit presentation SDL's view has no window, so
 * a resize observed then cannot measure the legacy status bar inset. */
static void restore_view(void)
{
  SDL_Event event={.type=SDL_WINDOWEVENT};
  event.window.event=SDL_WINDOWEVENT_RESTORED;
  SDL_PushEvent(&event);
}

@implementation RFPhotoPicker
- (void)dealloc
{
  [url release]; [image release]; [bytes release]; free(pixels);
  [super dealloc];
}
- (void)finish
{
  if (currentPicker!=self) return;
  currentPicker=nil;
  rf_photo_complete(token,result,[bytes bytes],(int)[bytes length],pixels,width,height);
  restore_view();
  [self autorelease];
}
- (void)imagePickerControllerDidCancel:(UIImagePickerController *)picker
{
  [picker dismissViewControllerAnimated:YES completion:^{ restore_view(); }];
  if (!started) [self finish];
}
- (void)documentPickerWasCancelled:(id)picker
{
  (void)picker;
  if (!started) [self finish];
}
- (void)start
{
  started=YES;
  rf_photo_complete(token,RF_PICK_BUSY,NULL,0,NULL,0,0);
  [NSThread detachNewThreadSelector:@selector(prepare) toTarget:self withObject:nil];
}
- (void)imagePickerController:(UIImagePickerController *)picker didFinishPickingMediaWithInfo:(NSDictionary *)info
{
  if (started) return;
  /* The file URL key is newer than the build SDK. A legacy library may
   * supply only the selected UIImage, never a user-entered path. */
  url=[[info objectForKey:@"UIImagePickerControllerImageURL"] retain];
  image=[[info objectForKey:UIImagePickerControllerOriginalImage] retain];
  [picker dismissViewControllerAnimated:YES completion:^{ restore_view(); }];
  [self start];
}
- (void)documentPicker:(id)picker didPickDocumentAtURL:(NSURL *)file
{
  (void)picker;
  if (started) return;
  url=[file retain]; imported=YES;
  [self start];
}
- (int)decode
{
  if ([url isFileURL]) {
    NSFileHandle *file=[NSFileHandle fileHandleForReadingAtPath:[url path]];
    @try { bytes=[[file readDataOfLength:RF_PHOTO_LIMIT+1] retain]; }
    @finally { [file closeFile]; }
  } else if (!imported && image && ![[image images] count]) {
    CGImageAlphaInfo alpha=CGImageGetAlphaInfo([image CGImage]);
    BOOL opaque=alpha==kCGImageAlphaNone || alpha==kCGImageAlphaNoneSkipLast || alpha==kCGImageAlphaNoneSkipFirst;
    bytes=[(opaque ? UIImageJPEGRepresentation(image,.92) : UIImagePNGRepresentation(image)) retain];
  }
  if ([bytes length]>RF_PHOTO_LIMIT) return RF_PICK_LARGE;
  int format=rf_photo_format([bytes bytes],[bytes length]);
  if (!format) return RF_PICK_INVALID;
  CGImageSourceRef source=CGImageSourceCreateWithData((CFDataRef)bytes,NULL);
  if (!source) return format==RF_HEIC ? RF_PICK_READY : RF_PICK_INVALID;
  NSDictionary *options=[NSDictionary dictionaryWithObjectsAndKeys:
    (id)kCFBooleanTrue,(id)kCGImageSourceCreateThumbnailFromImageAlways,
    (id)kCFBooleanTrue,(id)kCGImageSourceCreateThumbnailWithTransform,
    [NSNumber numberWithInt:RF_PREVIEW_EDGE],(id)kCGImageSourceThumbnailMaxPixelSize,nil];
  CGImageRef thumb=CGImageSourceGetCount(source)==1 ? CGImageSourceCreateThumbnailAtIndex(source,0,(CFDictionaryRef)options) : NULL;
  CFRelease(source);
  if (!thumb) return RF_PICK_INVALID;
  width=(int)CGImageGetWidth(thumb); height=(int)CGImageGetHeight(thumb);
  if (width>0 && height>0 && width<=RF_PREVIEW_EDGE && height<=RF_PREVIEW_EDGE) pixels=calloc((size_t)width*height,4);
  CGColorSpaceRef rgb=CGColorSpaceCreateDeviceRGB();
  CGContextRef context=pixels && rgb ? CGBitmapContextCreate(pixels,width,height,8,4*width,rgb,
    kCGImageAlphaPremultipliedLast|kCGBitmapByteOrder32Big) : NULL;
  if (rgb) CGColorSpaceRelease(rgb);
  if (context) {
    CGContextDrawImage(context,CGRectMake(0,0,width,height),thumb);
    CGContextRelease(context);
    /* SDL textures use straight alpha. */
    unsigned char *p=pixels;
    for (int i=0;i<width*height;i++,p+=4) if (p[3] && p[3]!=255)
      for (int k=0;k<3;k++) p[k]=(unsigned char)(p[k]*255/p[3]);
  }
  CGImageRelease(thumb);
  return context ? RF_PICK_READY : RF_PICK_INVALID;
}
- (void)prepare
{
  NSAutoreleasePool *pool=[[NSAutoreleasePool alloc] init];
  @try { result=[self decode]; }
  @catch (NSException *exception) { (void)exception; result=RF_PICK_INVALID; }
  /* Import mode supplies a disposable copy, not the user's original. */
  if (imported && [url isFileURL]) [[NSFileManager defaultManager] removeItemAtURL:url error:NULL];
  [self performSelectorOnMainThread:@selector(finish) withObject:nil waitUntilDone:NO];
  [pool drain];
}
@end

int rf_ios_photo_sources(void)
{ return NSClassFromString(@"UIDocumentPickerViewController") ? 2 : 1; }

int rf_ios_photo_open(SDL_Window *window,unsigned token,int document)
{
  UIViewController *root=[[rf_ios_host_view(window) window] rootViewController];
  if (currentPicker || !root || [root presentedViewController]) return 0;
  /* No @available runtime in the legacy toolchain. Check both additions
   * by selector/class before referencing their SDK declarations. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunguarded-availability"
  if (!document && [ALAssetsLibrary respondsToSelector:@selector(authorizationStatus)]) {
    ALAuthorizationStatus status=[ALAssetsLibrary authorizationStatus];
    if (status==ALAuthorizationStatusRestricted || status==ALAuthorizationStatusDenied) return 0;
  }
  RFPhotoPicker *delegate=[[RFPhotoPicker alloc] init];
  delegate->token=token;
  UIViewController *picker=nil;
  if (document) {
    Class cls=NSClassFromString(@"UIDocumentPickerViewController");
    NSArray *types=[NSArray arrayWithObjects:@"public.jpeg",@"public.png",@"public.heic",nil];
    UIDocumentPickerViewController *files=[[cls alloc] initWithDocumentTypes:types inMode:UIDocumentPickerModeImport];
    [files setDelegate:delegate]; picker=files;
#pragma clang diagnostic pop
  } else if ([UIImagePickerController isSourceTypeAvailable:UIImagePickerControllerSourceTypePhotoLibrary]) {
    UIImagePickerController *library=[[UIImagePickerController alloc] init];
    [library setSourceType:UIImagePickerControllerSourceTypePhotoLibrary];
    [library setMediaTypes:[NSArray arrayWithObject:@"public.image"]];
    [library setDelegate:delegate]; picker=library;
  }
  if (!picker) { [delegate release]; return 0; }
  currentPicker=delegate;
  [picker setModalPresentationStyle:UIModalPresentationFullScreen];
  [root presentViewController:picker animated:YES completion:nil];
  [picker release];
  return 1;
}
