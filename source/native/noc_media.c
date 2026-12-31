#include "noc_media.h"

#define STB_IMAGE_IMPLEMENTATION
#include "../deps/stb/stb_image.h"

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
    for (int j=y*h/th;j<(y+1)*h/th;j++) for (int i=x*w/tw;i<(x+1)*w/tw;i++) {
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

void rf_pack_thumbnail(unsigned char *rgba, int *width, int *height)
{ thumbnail(rgba,width,height,RF_PACK_EDGE); }

void rf_chat_thumbnail(unsigned char *rgba, int *width, int *height)
{ thumbnail(rgba,width,height,RF_CHAT_EDGE); }

size_t rf_media_pixels(const unsigned char *bytes, size_t length)
{
  int w, h, channels;
  if (!bytes || !length || length > 16u * 1024 * 1024 ||
      !stbi_info_from_memory(bytes, (int)length, &w, &h, &channels) ||
      w <= 0 || h <= 0 || (size_t)w > SIZE_MAX / 4 / (size_t)h) return 0;
  return (size_t)w * (size_t)h;
}

int rf_media_decode(const unsigned char *bytes, size_t length, size_t max_pixels,
                    unsigned char **rgba, int *width, int *height)
{
  *rgba = NULL;
  *width = 0;
  *height = 0;
  size_t pixels = rf_media_pixels(bytes, length);
  if (!pixels || pixels > max_pixels) return 0;
  int w = 0, h = 0, channels = 0;
  unsigned char *raw = stbi_load_from_memory(bytes, (int)length, &w, &h,
                                             &channels, 4);
  if (!raw) return 0;
  if (w <= 0 || h <= 0 || (size_t)w > max_pixels / (size_t)h) {
    stbi_image_free(raw);
    return 0;
  }
  *rgba = raw;
  *width = w;
  *height = h;
  return 1;
}