#ifndef RF_NOC_MEDIA_H
#define RF_NOC_MEDIA_H

#include <stddef.h>

/* Worker-only in-place previews. Never reduce the compressed cache or viewer. */
enum { RF_CHAT_EDGE = 384, RF_PACK_EDGE = 128 };
void rf_chat_thumbnail(unsigned char *rgba, int *width, int *height);
void rf_pack_thumbnail(unsigned char *rgba, int *width, int *height);

#ifndef RF_DECODE_BYTES
#define RF_DECODE_BYTES (4u * 1024 * 1024)
#endif
size_t rf_media_pixels(const unsigned char *bytes, size_t length);

/* Decode MESS artwork off the render thread. Decoding runs on the NOC
 * worker; the render loop only wraps the result in a texture. Returns 1 and
 * a caller-owned RGBA buffer (free() it) on success, 0 when the bytes are
 * not a decodable image or exceed max_pixels (bounding memory on a 1 GB
 * guest). Width and height are output in pixels. */
int rf_media_decode(const unsigned char *bytes, size_t length, size_t max_pixels,
                    unsigned char **rgba, int *width, int *height);

#endif