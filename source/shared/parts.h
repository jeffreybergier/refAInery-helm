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

/* LINE pack preview keys. The compose picker previews one asset of one pack
 * through the same bounded media rings as message artwork: a request rides
 * as (thread = room, event = "pack:<pack>/<asset>", part = 0). Pack ids are
 * "sticker-<digits>" / "emoji-<alnum>" and asset ids are [A-Za-z0-9_-], so
 * neither id contains the separator and the pair is unambiguous; message
 * events are Matrix ids and never start with "pack:", so the two request
 * kinds never collide. The worker's rf_media_request_path gates this prefix
 * to build the /api/mess/line-packs media fetch. Worst-case event length:
 * 5 (prefix) + 79 (RF_PACK_ID_SIZE-1) + 1 + 135 (RF_ASSET_ID_SIZE-1) + 1
 * (NUL) = 221, inside the 512-byte ring event field. */
#define RF_PACK_MEDIA_PREFIX "pack:"
#define RF_PACK_MEDIA_EVENT_SIZE 224

/* Build a pack preview event; 0 on success, -1 when an id is empty or the
 * event does not fit. */
static inline int rf_pack_media_event_of(char *out, size_t cap,
                                         const char *pack, const char *asset)
{
  if (!pack || !*pack || !asset || !*asset) return -1;
  int n = snprintf(out, cap, RF_PACK_MEDIA_PREFIX "%s/%s", pack, asset);
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

static inline int rf_pack_media_event_is(const char *event)
{
  return event && !strncmp(event, RF_PACK_MEDIA_PREFIX,
                           sizeof RF_PACK_MEDIA_PREFIX - 1);
}

/* Split a pack preview event into its pack length and asset pointer; 0 on
 * success, -1 when the event is not a well-formed pack preview key. The pack
 * id lives inside `event` between the prefix and the first '/', so it is NOT
 * NUL-terminated and *plen bounds it; the asset id runs to the end of
 * `event` and is NUL-terminated. Neither id contains '/' (both charsets
 * exclude it), so the first '/' is unambiguously the separator. */
static inline int rf_pack_media_event_parse(const char *event, size_t *plen,
                                            const char **asset)
{
  if (!rf_pack_media_event_is(event)) return -1;
  const char *sep = strchr(event, '/');
  if (!sep || sep == event + sizeof RF_PACK_MEDIA_PREFIX - 1 || !sep[1])
    return -1;
  *plen = (size_t)(sep - (event + sizeof RF_PACK_MEDIA_PREFIX - 1));
  *asset = sep + 1;
  return 0;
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

/* ------------------------------------------------------------------------
 * Compose artwork selection (the NOC `artwork` send array), flat-encoded.
 *
 * The composer encodes the attached standalone sticker / inline custom emoji
 * once, and the sync worker decodes it when it builds the /api/mess/send
 * payload, so the render loop never parses JSON. The stream is NUL-free and
 * uses the same length-prefixed vlq scheme as the parts stream above (values
 * are stored as value+1 so no encoded byte is ever zero):
 *
 *   per entry:
 *     's' | 'i'                       's' standalone sticker, 'i' inline emoji
 *     <vlq plen+1> <plen pack bytes>  pack id ("sticker-.." / "emoji-..")
 *     <vlq alen+1> <alen asset bytes> asset id
 *     [<vlq at+1>]                    inline emoji only: the UTF-16 code-unit
 *                                     offset of the insertion point in text
 *
 * An empty stream means "no artwork". As with rf_parts_add, an entry that
 * does not fit is skipped rather than truncated, and adding past the 16-entry
 * wire cap is refused. The encoder does not interpret pack/asset ids; rule
 * enforcement (sticker alone with empty text, emoji offsets in range) lives
 * in rf_artwork_validate, which mirrors the NOC send contract.
 * ---------------------------------------------------------------------- */

#define RF_ARTWORK_MAX 16

typedef struct { char *buf; size_t cap; size_t used; unsigned count; } RFArtworkOut;

typedef struct {
  char kind;                       /* 's' sticker, 'i' inline emoji */
  unsigned plen; const char *pack;
  unsigned alen; const char *asset;
  int has_at; unsigned at;         /* inline emoji offset (UTF-16 units) */
} RFArtworkPart;

typedef int (*rf_artwork_visit)(const RFArtworkPart *part, void *ctx);

static inline void rf_artwork_init(RFArtworkOut *out, char *buf, size_t cap)
{
  out->buf = buf; out->cap = cap; out->used = 0; out->count = 0;
  if (cap) buf[0] = 0;
}

/* Read one vlq; returns the advanced pointer, or NULL when malformed. */
static inline const char *rf_art_vlq(const char *p, const char *end, size_t *out)
{
  size_t value = 0;
  for (int shift = 0;; shift += 7) {
    if (p >= end) return NULL;
    unsigned char byte = (unsigned char)*p++;
    value |= (size_t)(byte & 0x7F) << shift;
    if (!(byte & 0x80)) { *out = value; return p; }
    if (shift >= 63) return NULL;
  }
}

/* Append one artwork entry; 0 on success, -1 when the kind is unknown, the
 * ids are empty/oversized, the 16-entry cap is reached, or it does not fit.
 * `at` is only read for kind 'i' and is stored as the UTF-16 code-unit
 * offset of the insertion point. */
static inline int rf_artwork_add(RFArtworkOut *out, char kind,
                                 const char *pack, size_t plen,
                                 const char *asset, size_t alen, unsigned at)
{
  if ((kind != 's' && kind != 'i') || !pack || !asset ||
      !plen || plen > 0xFFFF || !alen || alen > 0xFFFF ||
      out->count >= RF_ARTWORK_MAX)
    return -1;
  size_t pv = rf_vlq_size(plen + 1), av = rf_vlq_size(alen + 1);
  size_t tv = kind == 'i' ? rf_vlq_size((size_t)at + 1) : 0;
  /* kind + vlq(plen) + pack + vlq(alen) + asset + [vlq(at)] */
  size_t need = 1 + pv + plen + av + alen + tv;
  if (!out->cap || out->used + need + 1 > out->cap) return -1;
  char *p = out->buf + out->used;
  size_t rest = out->cap - out->used;
  p[0] = kind;
  size_t wrote = rf_vlq_put(p + 1, rest - 1, plen + 1);
  if (!wrote || wrote != pv) return -1;
  memcpy(p + 1 + pv, pack, plen);
  p += 1 + pv + plen; rest -= 1 + pv + plen;
  wrote = rf_vlq_put(p, rest, alen + 1);
  if (!wrote || wrote != av) return -1;
  memcpy(p + av, asset, alen);
  p += av + alen; rest -= av + alen;
  if (kind == 'i') {
    wrote = rf_vlq_put(p, rest, (size_t)at + 1);
    if (!wrote || wrote != tv) return -1;
  }
  out->used += need;
  out->buf[out->used] = 0;
  out->count++;
  return 0;
}

static inline int rf_artwork_add_sticker(RFArtworkOut *out, const char *pack,
                                         const char *asset)
{
  return rf_artwork_add(out, 's', pack, strlen(pack), asset, strlen(asset), 0);
}

static inline int rf_artwork_add_emoji(RFArtworkOut *out, const char *pack,
                                       const char *asset, unsigned at)
{
  return rf_artwork_add(out, 'i', pack, strlen(pack), asset, strlen(asset), at);
}

/* Walk an encoded selection; 0 on success, -1 on malformed input or when it
 * holds more than the 16-entry cap. Visit may return nonzero to stop early. */
static inline int rf_artwork_walk(const char *flat, rf_artwork_visit visit,
                                  void *ctx)
{
  if (!flat) return -1;
  const char *end = flat + strlen(flat);
  const char *p = flat;
  unsigned count = 0;
  while (p < end) {
    if (count >= RF_ARTWORK_MAX) return -1;
    char kind = *p++;
    if ((kind != 's' && kind != 'i') || p >= end) return -1;
    size_t value;
    const char *q = rf_art_vlq(p, end, &value);
    if (!q || value == 0 || value - 1 > 0xFFFF) return -1;
    size_t plen = value - 1;
    if ((size_t)(end - q) < plen) return -1;
    const char *pack = q; q += plen;
    q = rf_art_vlq(q, end, &value);
    if (!q || value == 0 || value - 1 > 0xFFFF) return -1;
    size_t alen = value - 1;
    if ((size_t)(end - q) < alen) return -1;
    const char *asset = q; q += alen;
    unsigned at = 0;
    int has_at = 0;
    if (kind == 'i') {
      q = rf_art_vlq(q, end, &value);
      if (!q || value == 0) return -1;
      at = (unsigned)(value - 1); has_at = 1;
    }
    RFArtworkPart part = { kind, (unsigned)plen, pack, (unsigned)alen, asset,
                           has_at, at };
    int rc = visit(&part, ctx);
    if (rc) return rc;
    p = q;
    ++count;
  }
  return 0;
}

/* Count UTF-16 code units in a UTF-8 string (a 4-byte sequence is a surrogate
 * pair and counts as two). Returns (size_t)-1 on malformed UTF-8. */
static inline size_t rf_utf16_len(const char *s, size_t len)
{
  size_t units = 0;
  for (size_t i = 0; i < len;) {
    unsigned char c = (unsigned char)s[i];
    size_t adv, add;
    if (c < 0x80) { adv = 1; add = 1; }
    else if ((c & 0xE0) == 0xC0) { adv = 2; add = 1; }
    else if ((c & 0xF0) == 0xE0) { adv = 3; add = 1; }
    else if ((c & 0xF8) == 0xF0) { adv = 4; add = 2; }
    else return (size_t)-1;
    if (i + adv > len) return (size_t)-1;
    for (size_t k = 1; k < adv; ++k)
      if (((unsigned char)s[i + k] & 0xC0) != 0x80) return (size_t)-1;
    /* Reject overlong forms, surrogates and out-of-range code points. */
    if (adv >= 2) {
      unsigned cp;
      if (adv == 2) cp = (unsigned)(c & 0x1Fu) << 6 | (unsigned)(s[i + 1] & 0x3F);
      else if (adv == 3)
        cp = (unsigned)(c & 0x0Fu) << 12 | (unsigned)(s[i + 1] & 0x3F) << 6 |
             (unsigned)(s[i + 2] & 0x3F);
      else cp = (unsigned)(c & 0x07u) << 18 | (unsigned)(s[i + 1] & 0x3F) << 12 |
                (unsigned)(s[i + 2] & 0x3F) << 6 | (unsigned)(s[i + 3] & 0x3F);
      size_t min = adv == 2 ? 0x80 : adv == 3 ? 0x800 : 0x10000;
      size_t max = adv == 2 ? 0x7FF : adv == 3 ? 0xFFFF : 0x10FFFF;
      if (cp < min || cp > max || (cp >= 0xD800 && cp <= 0xDFFF)) return (size_t)-1;
    }
    i += adv; units += add;
  }
  return units;
}

/* 1 when a UTF-16 offset lands on a UTF-8 character boundary within the text
 * (or equals its total UTF-16 length), else 0. Malformed UTF-8 returns 0. */
static inline int rf_utf16_position(const char *s, size_t len, size_t offset, size_t *byte)
{
  size_t units = 0;
  for (size_t i = 0; i < len;) {
    if (units == offset) { *byte = i; return 1; }
    unsigned char c = (unsigned char)s[i];
    size_t adv, add;
    if (c < 0x80) { adv = 1; add = 1; }
    else if ((c & 0xE0) == 0xC0) { adv = 2; add = 1; }
    else if ((c & 0xF0) == 0xE0) { adv = 3; add = 1; }
    else if ((c & 0xF8) == 0xF0) { adv = 4; add = 2; }
    else return 0;
    if (i + adv > len) return 0;
    for (size_t k = 1; k < adv; ++k)
      if (((unsigned char)s[i + k] & 0xC0) != 0x80) return 0;
    i += adv; units += add;
  }
  *byte = len;
  return units == offset;
}

static inline int rf_utf16_boundary(const char *s, size_t len, size_t offset)
{
  size_t byte;
  return rf_utf16_position(s, len, offset, &byte);
}

/* Validate an encoded selection against the /api/mess/send artwork contract:
 * 1..16 entries; ids drawn from the NOC charset; a sticker pack is sent alone
 * with empty text and no offset; inline emoji carry non-decreasing UTF-16
 * offsets that land on character boundaries within the text. `text`/`text_len`
 * is the exact outgoing draft. Returns 0 on success, -1 otherwise. */
static inline int rf_art_pack_ok(const char *pack, unsigned plen)
{
  /* sticker-<1..20 digits> | emoji-<1..64 alnum> */
  if (plen >= 8 && plen <= 28 && !memcmp(pack, "sticker-", 8)) {
    unsigned n = plen - 8;
    if (n < 1 || n > 20) return 0;
    for (unsigned i = 8; i < plen; ++i)
      if (pack[i] < '0' || pack[i] > '9') return 0;
    return 1;
  }
  if (plen > 6 && plen <= 70 && !memcmp(pack, "emoji-", 6)) {
    unsigned n = plen - 6;
    if (n < 1 || n > 64) return 0;
    for (unsigned i = 6; i < plen; ++i)
      if (!((pack[i] >= 'a' && pack[i] <= 'z') ||
            (pack[i] >= 'A' && pack[i] <= 'Z') ||
            (pack[i] >= '0' && pack[i] <= '9'))) return 0;
    return 1;
  }
  return 0;
}

static inline int rf_art_asset_ok(const char *asset, unsigned alen)
{
  /* [A-Za-z0-9_-]{1..128} */
  if (alen < 1 || alen > 128) return 0;
  for (unsigned i = 0; i < alen; ++i)
    if (!((asset[i] >= 'a' && asset[i] <= 'z') ||
          (asset[i] >= 'A' && asset[i] <= 'Z') ||
          (asset[i] >= '0' && asset[i] <= '9') ||
          asset[i] == '-' || asset[i] == '_')) return 0;
  return 1;
}

static inline int rf_art_is_sticker(const RFArtworkPart *part)
{
  return part->plen >= 8 && !memcmp(part->pack, "sticker-", 8);
}

typedef struct { RFArtworkPart parts[RF_ARTWORK_MAX]; unsigned n; } RFArtCollect;

static int rf_art_collect(const RFArtworkPart *part, void *ctx)
{
  RFArtCollect *c = ctx;
  if (c->n >= RF_ARTWORK_MAX) return 1;
  c->parts[c->n++] = *part;
  return 0;
}

/* Validate an encoded selection against the /api/mess/send artwork contract,
 * mirroring the NOC validateArtwork rules: 1..16 entries; ids drawn from the
 * NOC charset; a sticker pack is sent alone with empty text and no offset;
 * inline emoji carry non-decreasing UTF-16 offsets that land on character
 * boundaries of a well-formed text. `text`/`text_len` is the exact outgoing
 * draft. Returns 0 on success, -1 otherwise. */
static inline int rf_artwork_validate(const char *flat, const char *text,
                                      size_t text_len)
{
  if (!flat || !*flat) return -1;              /* empty = no artwork */
  RFArtCollect got = { { 0 }, 0 };
  if (rf_artwork_walk(flat, rf_art_collect, &got) != 0) return -1;
  unsigned n = got.n;
  if (n < 1 || n > RF_ARTWORK_MAX) return -1;
  for (unsigned i = 0; i < n; ++i)
    if (!rf_art_pack_ok(got.parts[i].pack, got.parts[i].plen) ||
        !rf_art_asset_ok(got.parts[i].asset, got.parts[i].alen)) return -1;
  if (!got.parts[0].has_at || rf_art_is_sticker(&got.parts[0])) {
    /* Standalone sticker or emoji image: one entry, empty text, no offset. */
    if (n != 1 || text_len != 0 || got.parts[0].has_at) return -1;
    return 0;
  }
  /* Inline emoji: the whole text must be well-formed and every offset must
   * land on a character boundary, non-decreasing, within the text. */
  if (rf_utf16_len(text ? text : "", text_len) == (size_t)-1) return -1;
  unsigned previous = 0;
  for (unsigned i = 0; i < n; ++i) {
    if (rf_art_is_sticker(&got.parts[i])) return -1;  /* no mixing */
    if (!got.parts[i].has_at) return -1;
    if (got.parts[i].at < previous) return -1;
    if (!rf_utf16_boundary(text ? text : "", text_len, got.parts[i].at))
      return -1;
    previous = got.parts[i].at;
  }
  return 0;
}

typedef struct { char *out; size_t cap; size_t used; int bad; } RFArtJson;

static int rf_art_json_append(RFArtJson *j, const char *s)
{
  size_t n = strlen(s);
  if (j->bad || j->used + n + 1 > j->cap) { j->bad = 1; return 1; }
  memcpy(j->out + j->used, s, n + 1);
  j->used += n;
  return 0;
}

static int rf_art_json_one(const RFArtworkPart *part, void *ctx)
{
  RFArtJson *j = ctx;
  if (j->bad) return 1;
  if (j->used > 1 && rf_art_json_append(j, ",") != 0) return 1;
  /* Pack and asset ids are drawn from a JSON-safe charset (letters, digits,
   * '-', '_'), so they need no escaping. A sticker omits the offset. */
  char head[320];
  int n = snprintf(head, sizeof head, "{\"pack\":\"%.*s\",\"asset\":\"%.*s\"",
                   (int)part->plen, part->pack, (int)part->alen, part->asset);
  if (n < 0 || (size_t)n >= sizeof head || rf_art_json_append(j, head) != 0) {
    j->bad = 1;
    return 1;
  }
  if (part->kind == 'i') {
    char at[32];
    n = snprintf(at, sizeof at, ",\"at\":%u", part->at);
    if (n < 0 || (size_t)n >= sizeof at || rf_art_json_append(j, at) != 0) {
      j->bad = 1;
      return 1;
    }
  }
  return rf_art_json_append(j, "}");
}

/* Build the /api/mess/send `artwork` JSON array from an encoded selection.
 * An empty stream yields "[]". Returns 0 on success, -1 when the stream is
 * malformed or the output would not fit (the buffer is left unspecified). */
static inline int rf_artwork_json(char *out, size_t cap, const char *flat)
{
  if (!out || cap == 0) return -1;
  out[0] = 0;
  if (!flat) return -1;
  RFArtJson j = { out, cap, 0, 0 };
  if (rf_art_json_append(&j, "[") != 0) return -1;
  if (rf_artwork_walk(flat, rf_art_json_one, &j) != 0) return -1;
  if (rf_art_json_append(&j, "]") != 0) return -1;
  return j.bad ? -1 : 0;
}

/* ---- Inline-emoji placeholder resolution (rich compose) ------------------
 * Bind only inserted diamonds. One-based byte positions distinguish them
 * from literal diamonds; zero denotes a legacy numbered draft token. */
#define RF_DIAMOND "◆"
typedef struct { const char *pack; const char *asset; size_t marker; } RFArtChoice;

/* Match a "[LINE emoji <n>]" placeholder at p; return its byte length, or 0
 * when p does not start one. n is stored in *number (always >= 1). */
static inline size_t rf_art_token_match(const char *p, unsigned *number)
{
  static const char prefix[] = "[LINE emoji ";
  const size_t plen = sizeof prefix - 1;
  if (strncmp(p, prefix, plen) != 0) return 0;
  const char *q = p + plen;
  unsigned n = 0;
  int digits = 0;
  while (*q >= '0' && *q <= '9') {
    if (n > 1000000u) return 0;
    n = n * 10u + (unsigned)(*q - '0');
    ++q; ++digits;
  }
  if (!digits || *q != ']' || n < 1) return 0;
  *number = n;
  return (size_t)(q + 1 - p);
}

/* Resolve a draft into the exact text and inline-emoji artwork to send. Each
 * recognized placeholder whose number is within token_n is removed from the
 * text and appended to `out` (already initialised via rf_artwork_init) with
 * its offset in the remaining stripped text, in UTF-16 code units. A
 * placeholder with no recorded choice is kept as literal text. `text` is
 * NUL-terminated and never overflows text_cap. */
static inline void rf_compose_resolve(const char *draft, const RFArtChoice *tokens,
                                      size_t token_n, char *text, size_t text_cap,
                                      RFArtworkOut *out)
{
  if (!text_cap) return;
  size_t used = 0;
  const char *p = draft ? draft : "";
  while (*p && used + 1 < text_cap) {
    unsigned number = 0;
    size_t tok = rf_art_token_match(p, &number);
    if (tok && number<=token_n && tokens[number-1].marker) tok=0;
    if (!strncmp(p,RF_DIAMOND,sizeof RF_DIAMOND-1)) {
      for (size_t i=0;i<token_n;i++) if (tokens[i].marker==(size_t)(p-draft)+1) {
        number=(unsigned)i+1;
        tok=sizeof RF_DIAMOND-1;
        break;
      }
    }
    if (tok && number >= 1 && number <= (unsigned)token_n) {
      size_t u16 = rf_utf16_len(text, used);
      unsigned at = u16 == (size_t)-1 ? 0u : (unsigned)u16;
      (void)rf_artwork_add_emoji(out, tokens[number - 1].pack,
                                 tokens[number - 1].asset, at);
      p += tok;
    } else {
      text[used++] = *p++;
    }
  }
  text[used] = '\0';
}

#endif