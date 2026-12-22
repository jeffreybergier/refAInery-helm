#ifndef RF_NOC_MEDIA_PATH_H
#define RF_NOC_MEDIA_PATH_H

#include <stdio.h>

static inline int rf_media_encode_key(char *out, size_t cap, size_t *offset, const char *value)
{
  static const char hex[] = "0123456789ABCDEF";
  for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
    unsigned char c = *p;
    int plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
      (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
    if (cap - *offset <= (plain ? 1u : 3u)) return 0;
    if (plain) out[(*offset)++] = (char)c;
    else {
      out[(*offset)++] = '%';
      out[(*offset)++] = hex[c >> 4];
      out[(*offset)++] = hex[c & 15];
    }
  }
  out[*offset] = '\0';
  return 1;
}

/* Encode a complete artwork request. -1 selects message-level artwork. */
static inline int rf_media_path(char *path, size_t cap, const char *thread, const char *event, int part)
{
  if (!thread || !*thread || !event || !*event || part < -1 || part >= 64) return 0;
  int wrote = snprintf(path, cap, "/api/mess/media?id=");
  if (wrote < 0 || (size_t)wrote >= cap) return 0;
  size_t n = (size_t)wrote;
  if (!rf_media_encode_key(path, cap, &n, thread)) return 0;
  wrote = snprintf(path + n, cap - n, "&event=");
  if (wrote < 0 || (size_t)wrote >= cap - n) return 0;
  n += (size_t)wrote;
  if (!rf_media_encode_key(path, cap, &n, event)) return 0;
  if (part < 0) return 1;
  wrote = snprintf(path + n, cap - n, "&part=%d", part);
  return wrote >= 0 && (size_t)wrote < cap - n;
}
#endif
