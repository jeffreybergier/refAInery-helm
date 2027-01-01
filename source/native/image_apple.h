/* Shared by the Apple codec and private photo selections. Worker only.
 * Return owned straight-alpha RGBA, never UIKit/AppKit objects. */
#ifdef RF_MAC
#include <ApplicationServices/ApplicationServices.h>
#else
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#endif

static int apple_image(const unsigned char *bytes,size_t length,size_t limit,int edge,
                        unsigned char **rgba,int *width,int *height)
{
  CFDataRef data=CFDataCreateWithBytesNoCopy(NULL,bytes,(CFIndex)length,kCFAllocatorNull);
  if (!data) return 0;
  CGImageSourceRef source=CGImageSourceCreateWithData(data,NULL);
  CFRelease(data);
  if (!source) return 0;
  if (CGImageSourceGetCount(source)!=1) { CFRelease(source); return 0; }
  CFNumberRef size=CFNumberCreate(NULL,kCFNumberIntType,&edge);
  const void *keys[]={kCGImageSourceCreateThumbnailFromImageAlways,kCGImageSourceThumbnailMaxPixelSize,
                      kCGImageSourceCreateThumbnailWithTransform};
  const void *values[]={kCFBooleanTrue,size,kCFBooleanTrue};
  CFDictionaryRef opts=size ? CFDictionaryCreate(NULL,keys,values,3,&kCFTypeDictionaryKeyCallBacks,
                                                  &kCFTypeDictionaryValueCallBacks) : NULL;
  CGImageRef image=opts ? CGImageSourceCreateThumbnailAtIndex(source,0,opts) : NULL;
  if (opts) CFRelease(opts);
  if (size) CFRelease(size);
  CFRelease(source);
  if (!image) return 0;
  size_t w=CGImageGetWidth(image),h=CGImageGetHeight(image);
  unsigned char *pixels=w && h && w<=(size_t)edge && h<=(size_t)edge && w*h<=limit ? calloc(w*h,4) : NULL;
  CGColorSpaceRef rgb=pixels ? CGColorSpaceCreateDeviceRGB() : NULL;
  CGContextRef ctx=rgb ? CGBitmapContextCreate(pixels,w,h,8,w*4,rgb,kCGImageAlphaPremultipliedLast|kCGBitmapByteOrder32Big) : NULL;
  if (rgb) CGColorSpaceRelease(rgb);
  if (!ctx) { free(pixels); CGImageRelease(image); return 0; }
  CGContextDrawImage(ctx,CGRectMake(0,0,(CGFloat)w,(CGFloat)h),image);
  CGContextRelease(ctx);
  CGImageRelease(image);
  for (size_t i=0;i<w*h;++i) {
    unsigned char *p=pixels+4*i;
    if (p[3] && p[3]!=255) for (int k=0;k<3;++k) p[k]=(unsigned char)(p[k]*255/p[3]);
  }
  *rgba=pixels; *width=(int)w; *height=(int)h;
  return 1;
}
