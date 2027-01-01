/* Worker-only ImageIO subsampling. Keep the same input limit as the portable
 * decoder and return an owned, opaque RGBA buffer, not UIKit objects. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

static int podcast_jpeg(const unsigned char *bytes,size_t length,size_t limit,
                        unsigned char **rgba,int *width,int *height)
{
  CFDataRef data=CFDataCreateWithBytesNoCopy(NULL,bytes,(CFIndex)length,kCFAllocatorNull);
  if (!data) return 0;
  CGImageSourceRef source=CGImageSourceCreateWithData(data,NULL);
  CFRelease(data);
  if (!source) return 0;
  int edge=RF_POD_EDGE;
  CFNumberRef size=CFNumberCreate(NULL,kCFNumberIntType,&edge);
  const void *keys[]={kCGImageSourceCreateThumbnailFromImageAlways,kCGImageSourceThumbnailMaxPixelSize};
  const void *values[]={kCFBooleanTrue,size};
  CFDictionaryRef opts=size ? CFDictionaryCreate(NULL,keys,values,2,&kCFTypeDictionaryKeyCallBacks,
                                                  &kCFTypeDictionaryValueCallBacks) : NULL;
  CGImageRef image=opts && CGImageSourceGetCount(source)==1 ? CGImageSourceCreateThumbnailAtIndex(source,0,opts) : NULL;
  if (opts) CFRelease(opts);
  if (size) CFRelease(size);
  CFRelease(source);
  if (!image) return 0;
  size_t w=CGImageGetWidth(image),h=CGImageGetHeight(image);
  unsigned char *pixels=w && h && w<=RF_POD_EDGE && h<=RF_POD_EDGE && w*h<=limit ? calloc(w*h,4) : NULL;
  CGColorSpaceRef rgb=pixels ? CGColorSpaceCreateDeviceRGB() : NULL;
  CGContextRef ctx=rgb ? CGBitmapContextCreate(pixels,w,h,8,w*4,rgb,kCGImageAlphaPremultipliedLast|kCGBitmapByteOrder32Big) : NULL;
  if (rgb) CGColorSpaceRelease(rgb);
  if (!ctx) { free(pixels); CGImageRelease(image); return 0; }
  CGContextDrawImage(ctx,CGRectMake(0,0,(CGFloat)w,(CGFloat)h),image);
  CGContextRelease(ctx);
  CGImageRelease(image);
  *rgba=pixels; *width=(int)w; *height=(int)h;
  return 1;
}
