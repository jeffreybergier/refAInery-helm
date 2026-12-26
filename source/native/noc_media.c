#include "noc_media.h"

#define STB_IMAGE_IMPLEMENTATION
#include "../deps/stb/stb_image.h"

#include <limits.h>
#include <stdint.h>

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