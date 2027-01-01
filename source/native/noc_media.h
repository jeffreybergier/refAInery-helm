#ifndef RF_NOC_MEDIA_H
#define RF_NOC_MEDIA_H

#include <stddef.h>

/* Worker-only in-place previews. Never reduce the compressed cache or viewer. */
/* A 40-point podcast cover at up to 3x, rounded up to 128 pixels. */
enum { RF_CHAT_EDGE = 384, RF_PACK_EDGE = 128, RF_POD_EDGE = 128 };
void rf_podcast_thumbnail(unsigned char *rgba, int *width, int *height);
int rf_podcast_decode(const unsigned char *bytes,size_t length,size_t max_pixels,
                      unsigned char **rgba,int *width,int *height);
void rf_chat_thumbnail(unsigned char *rgba, int *width, int *height);
void rf_pack_thumbnail(unsigned char *rgba, int *width, int *height);

/* Encode only bounded, already resized pixels. Caller frees the result. */
enum { RF_THUMB_MAX = 640 * 1024 };
unsigned char *rf_thumbnail_encode(const unsigned char *rgba, int w, int h, size_t *size);

#ifndef RF_DECODE_BYTES
#define RF_DECODE_BYTES (4u * 1024 * 1024)
#endif
/* NULL on success. If external, retain the input for system handoff;
 * otherwise caller frees *out (zero dimensions mean literal UTF-8). */
const char *rf_attachment_decode(const unsigned char *bytes,size_t n,
                                 unsigned char **out,int *width,int *height,int *external);
size_t rf_media_pixels(const unsigned char *bytes, size_t length);
/* Validate source limits before dispatch. edge=0 requests original dimensions. */
int rf_image_decode(const unsigned char *bytes,size_t length,size_t max_pixels,int edge,
                    unsigned char **rgba,int *width,int *height);

/* Decode artwork on a worker. Only the render loop wraps the result in a
 * texture. Returns 1 and a caller-owned RGBA buffer (free() it) on success,
 * 0 for invalid images or inputs exceeding max_pixels (bounding memory on a 1 GB
 * guest). Width and height are output in pixels. */
int rf_media_decode(const unsigned char *bytes, size_t length, size_t max_pixels,
                    unsigned char **rgba, int *width, int *height);

#endif