#include "noc_media.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <limits.h>

int rf_media_decode(const unsigned char *bytes, size_t length, size_t max_pixels,
                    unsigned char **rgba, int *width, int *height)
{
  *rgba = NULL;
  *width = 0;
  *height = 0;
  if (!bytes || !length || length > (size_t)(16 * 1024 * 1024)) return 0;
  int w = 0, h = 0, channels = 0;
  unsigned char *raw = stbi_load_from_memory(bytes, (int)length, &w, &h,
                                             &channels, 4);
  if (!raw) return 0;
  if (w <= 0 || h <= 0 || (size_t)w * (size_t)h > max_pixels) {
    stbi_image_free(raw);
    return 0;
  }
  *rgba = raw;
  *width = w;
  *height = h;
  return 1;
}