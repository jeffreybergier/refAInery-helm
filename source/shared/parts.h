#ifndef RF_PARTS_H
#define RF_PARTS_H

/* Flat serialization of NOC MESS message parts.
 *
 * The sync worker encodes parts once, when history commits, and the UI
 * decodes them linearly, so the render loop never parses JSON. The stream
 * is NUL terminated and never contains interior NUL bytes (it must survive
 * SQLite TEXT and strlen-based bounds): 
 *   't' <vlq len+1> <len utf-8 bytes>              text part
 *   'e' <vlq len+1> <len utf-8 bytes> <'0'|'1'>    emoji part
 * vlq is base-128, low bits first, high bit as continuation; storing len+1
 * keeps every byte non-zero. An empty string is the empty message. A part
 * that does not fit is skipped by the encoder rather than truncating. */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef struct { char kind; unsigned len; const char *data; int avail; } RFPart;

typedef struct { char *buf; size_t cap; size_t used; } RFPartsOut;

static inline void rf_parts_init(RFPartsOut *out, char *buf, size_t cap)
{
  out->buf = buf; out->cap = cap; out->used = 0;
  if (cap) buf[0] = 0;
}

static inline size_t rf_vlq_size(size_t value)
{
  size_t n = 1;
  while ((value >>= 7) != 0) ++n;
  return n;
}

static inline int rf_vlq_put(char *out, size_t cap, size_t value)
{
  size_t i = 0;
  while (value >= 0x80) {
    if (i + 1 >= cap) return 0;
    out[i++] = (char)(0x80 | (value & 0x7F));
    value >>= 7;
  }
  if (i + 1 > cap) return 0;
  out[i++] = (char)value;
  return i;
}

/* Append one part; 0 on success, -1 when kind is unknown or it does not fit. */
static inline int rf_parts_add(RFPartsOut *out, char kind, const char *s,
                               size_t len, int avail)
{
  if ((kind != 't' && kind != 'e') || !s || len > 0xFFFF) return -1;
  size_t vlen = rf_vlq_size(len + 1);
  size_t need = 1 + vlen + len + (kind == 'e' ? 1 : 0);
  if (!out->cap || out->used + need + 1 > out->cap) return -1;
  char *p = out->buf + out->used;
  p[0] = kind;
  size_t wrote = rf_vlq_put(p + 1, vlen + 1, len + 1);
  if (!wrote || wrote != vlen) return -1;
  memcpy(p + 1 + vlen, s, len);
  if (kind == 'e') p[1 + vlen + len] = avail ? '1' : '0';
  out->used += need;
  out->buf[out->used] = 0;
  return 0;
}

static inline int rf_parts_add_text(RFPartsOut *out, const char *s)
{
  return rf_parts_add(out, 't', s, strlen(s), 0);
}

static inline int rf_parts_add_emoji(RFPartsOut *out, const char *s, int avail)
{
  return rf_parts_add(out, 'e', s, strlen(s), avail);
}

typedef int (*rf_part_visit)(const RFPart *part, void *ctx);

/* Artwork cache key layout: thread \x1F event \x1F part index, where part
 * -1 is the message's own standalone media. Matrix ids never contain \x1F,
 * so matching on the (thread, event) prefix stays unambiguous. 0 on
 * success, -1 when the key does not fit. */
static inline int rf_media_key_of(char *out, size_t cap, const char *thread,
                                  const char *event, int part)
{
  int n = snprintf(out, cap, "%s\x1f%s\x1f%d", thread, event, part);
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* Match a cached artwork key against the (thread, event) pair a row
 * renders; the part suffix is irrelevant to the match. */
static inline int rf_media_key_match(const char *key, const char *thread,
                                     const char *event)
{
  size_t tlen = strlen(thread), elen = strlen(event);
  return !strncmp(key, thread, tlen) && key[tlen] == '\x1f' &&
    !strncmp(key + tlen + 1, event, elen) && key[tlen + 1 + elen] == '\x1f';
}

/* Walk an encoded stream; 0 on success, -1 on malformed input. Visit may
 * return nonzero to stop the walk early. */
static inline int rf_parts_walk(const char *flat, rf_part_visit visit, void *ctx)
{
  if (!flat) return -1;
  const char *end = flat + strlen(flat);
  const char *p = flat;
  while (p < end) {
    char kind = *p++;
    if ((kind != 't' && kind != 'e') || p >= end) return -1;
    size_t value = 0;
    for (int shift = 0; p < end; shift += 7) {
      unsigned char byte = (unsigned char)*p++;
      value |= (size_t)(byte & 0x7F) << shift;
      if (shift >= 63) return -1;
      if (!(byte & 0x80)) break;
      if (p >= end) return -1;
    }
    if (value == 0) return -1;
    size_t len = value - 1;
    if (len > 0xFFFF) return -1;
    if ((size_t)(end - p) < len + (kind == 'e' ? 1 : 0)) return -1;
    RFPart part = { kind, (unsigned)len, p,
                    kind == 'e' && p[len] == '1' };
    p += len + (kind == 'e' ? 1 : 0);
    int rc = visit(&part, ctx);
    if (rc) return rc;
  }
  return 0;
}

#endif