#include "noc_media.h"

#include "mail_limits.h"
#include "mail_decode_budget.h"
#define STB_IMAGE_IMPLEMENTATION
#include "../deps/stb/stb_image.h"
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../deps/stb/stb_image_write.h"

#include <limits.h>
#include <stdint.h>

static void thumbnail(unsigned char *rgba, int *width, int *height, int edge)
{
  int w=*width, h=*height, longest=w>h ? w : h;
  if (longest<=edge) return;
  int tw=(int)(((int64_t)w*edge+longest-1)/longest);
  int th=(int)(((int64_t)h*edge+longest-1)/longest);
  /* Alpha-weighted box filter; destination never overtakes the source. */
  for (int y=0;y<th;y++) for (int x=0;x<tw;x++) {
    uint64_t sum[4]={0};
    int n=0;
    int y0=(int)((int64_t)y*h/th),y1=(int)((int64_t)(y+1)*h/th);
    int x0=(int)((int64_t)x*w/tw),x1=(int)((int64_t)(x+1)*w/tw);
    for (int j=y0;j<y1;j++) for (int i=x0;i<x1;i++) {
      const unsigned char *pixel=rgba+4*(j*w+i);
      for (int c=0;c<3;c++) sum[c]+=pixel[c]*pixel[3];
      sum[3]+=pixel[3];
      n++;
    }
    unsigned char *dst=rgba+4*(y*tw+x);
    for (int c=0;c<3;c++) dst[c]=sum[3] ? (unsigned char)(sum[c]/sum[3]) : 0;
    dst[3]=(unsigned char)(sum[3]/n);
  }
  *width=tw;
  *height=th;
}

void rf_podcast_thumbnail(unsigned char *rgba, int *width, int *height)
{ thumbnail(rgba,width,height,RF_POD_EDGE); }

void rf_pack_thumbnail(unsigned char *rgba, int *width, int *height)
{ thumbnail(rgba,width,height,RF_PACK_EDGE); }

void rf_chat_thumbnail(unsigned char *rgba, int *width, int *height)
{ thumbnail(rgba,width,height,RF_CHAT_EDGE); }

typedef struct { unsigned char *bytes; size_t used; } ThumbBuffer;

static void thumbnail_write(void *opaque, void *bytes, int n)
{
  ThumbBuffer *out=opaque;
  if (n<0 || (size_t)n>RF_THUMB_MAX-out->used) {
    out->used=RF_THUMB_MAX;
    return;
  }
  memcpy(out->bytes+out->used,bytes,(size_t)n);
  out->used+=(size_t)n;
}

unsigned char *rf_thumbnail_encode(const unsigned char *rgba, int w, int h, size_t *size)
{
  *size=0;
  if (!rgba || w<1 || h<1 || w>RF_CHAT_EDGE || h>RF_CHAT_EDGE) return NULL;
  ThumbBuffer out={malloc(RF_THUMB_MAX),0};
  if (!out.bytes) return NULL;
  int alpha=0;
  for (int i=3;i<w*h*4 && !alpha;i+=4) alpha=rgba[i]!=255;
  /* Use a bounded streaming writer, not a second full-size image. RLE TGA
   * preserves transparency without a compressor workspace or a new codec. */
  int ok=alpha ? stbi_write_tga_to_func(thumbnail_write,&out,w,h,4,rgba) :
    stbi_write_jpg_to_func(thumbnail_write,&out,w,h,4,rgba,85);
  if (!ok || !out.used || out.used>=RF_THUMB_MAX) { free(out.bytes); return NULL; }
  *size=out.used;
  return out.bytes;
}

size_t rf_media_pixels(const unsigned char *bytes, size_t length)
{
  int w, h, channels;
  if (!bytes || !length || length > 16u * 1024 * 1024 ||
      !stbi_info_from_memory(bytes, (int)length, &w, &h, &channels) ||
      w <= 0 || h <= 0 || (size_t)w > SIZE_MAX / 4 / (size_t)h) return 0;
  return (size_t)w * (size_t)h;
}

#if defined(RF_IOS_JPEG) || defined(RF_MAC)
#include "image_apple.h"
#elif defined(__EMSCRIPTEN__)
int web_image(const unsigned char *,size_t,size_t,int,unsigned char **,int *,int *);
#endif

// @relation(RF-SW-HELM-IMG-003, scope=line, role=Implementation)
int rf_image_decode(const unsigned char *bytes,size_t length,size_t max_pixels,int edge,
                    unsigned char **rgba,int *width,int *height)
{
  *rgba = NULL;
  *width = 0;
  *height = 0;
  size_t pixels = rf_media_pixels(bytes, length);
  if (!pixels || pixels > max_pixels || edge<0) return 0;
  int w = 0, h = 0, channels = 0;
#if defined(RF_IOS_JPEG) || defined(RF_MAC) || defined(__EMSCRIPTEN__)
  /* Never retry a native rejection with a different decoder. Legacy TGA,
   * GIF and test PNM retain the existing portable format policy. */
  if (length>=8 && ((bytes[0]==255 && bytes[1]==216) || !memcmp(bytes,"\x89PNG\r\n\x1a\n",8))) {
    if (!stbi_info_from_memory(bytes,(int)length,&w,&h,&channels)) return 0;
    int bound=w>h ? w : h;
    if (edge && bound>edge) bound=edge;
#ifdef __EMSCRIPTEN__
    int native=web_image(bytes,length,pixels,bound,rgba,width,height);
    if (native>=0) return native;
#else
    return apple_image(bytes,length,pixels,bound,rgba,width,height);
#endif
  }
#endif
  unsigned char *raw = stbi_load_from_memory(bytes, (int)length, &w, &h,
                                             &channels, 4);
  if (!raw) return 0;
  if (w <= 0 || h <= 0 || (size_t)w > max_pixels / (size_t)h) {
    stbi_image_free(raw);
    return 0;
  }
  if (edge && (w>edge || h>edge)) {
    thumbnail(raw,&w,&h,edge);
    unsigned char *small=realloc(raw,(size_t)w*h*4);
    if (small) raw=small;
  }
  *rgba = raw;
  *width = w;
  *height = h;
  return 1;
}

int rf_media_decode(const unsigned char *bytes,size_t length,size_t max_pixels,
                    unsigned char **rgba,int *width,int *height)
{ return rf_image_decode(bytes,length,max_pixels,0,rgba,width,height); }

int rf_podcast_decode(const unsigned char *bytes,size_t length,size_t max_pixels,
                      unsigned char **rgba,int *width,int *height)
{
  return rf_image_decode(bytes,length,max_pixels,RF_POD_EDGE,rgba,width,height);
}

#include "attachment_decode.h"