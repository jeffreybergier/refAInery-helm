#include "parts.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct { RFPart parts[8]; size_t n; } Collect;

static int collect(const RFPart *part, void *ctx)
{
  Collect *c = ctx;
  assert(c->n < sizeof c->parts / sizeof c->parts[0]);
  c->parts[c->n].kind = part->kind;
  c->parts[c->n].len = part->len;
  c->parts[c->n].data = part->data;
  c->parts[c->n].avail = part->avail;
  c->n++;
  return 0;
}

static int stopper(const RFPart *part, void *ctx)
{
  (void)part;
  (void)ctx;
  return 1;
}

int main(void)
{
  char flat[256];
  RFPartsOut out;
  rf_parts_init(&out, flat, sizeof flat);
  assert(!flat[0]);
  assert(rf_parts_add_text(&out, "hello ") == 0);
  assert(rf_parts_add_emoji(&out, "🎉", 1) == 0);
  assert(rf_parts_add_text(&out, "☕ world") == 0);
  assert(rf_parts_add_emoji(&out, "🙂", 0) == 0);

  Collect got = { 0 };
  assert(rf_parts_walk(flat, collect, &got) == 0);
  assert(got.n == 4);
  assert(got.parts[0].kind == 't' && got.parts[0].len == 6 &&
         !memcmp(got.parts[0].data, "hello ", 6) && !got.parts[0].avail);
  assert(got.parts[1].kind == 'e' && got.parts[1].len == 4 && got.parts[1].avail == 1);
  assert(got.parts[2].kind == 't' && got.parts[2].len == 9);
  assert(!memcmp(got.parts[2].data, "\xe2\x98\x95 world", 9));
  assert(got.parts[3].kind == 'e' && got.parts[3].len == 4 && got.parts[3].avail == 0);

  /* Empty stream walks clean. */
  rf_parts_init(&out, flat, sizeof flat);
  got.n = 0;
  assert(rf_parts_walk(flat, collect, &got) == 0 && got.n == 0);

  /* Overflow is refused and leaves the stream terminated. */
  char tiny[8];
  RFPartsOut small;
  rf_parts_init(&small, tiny, sizeof tiny);
  assert(rf_parts_add_text(&small, "0123456789") == -1);
  assert(small.buf[small.used] == 0);
  assert(rf_parts_add_emoji(&small, "x", 0) == 0);
  assert(rf_parts_add_emoji(&small, "abcdef", 0) == -1);

  /* Malformed streams are rejected. */
  static const char *const bad[] = { "\x1f", "t", "tx", "tx\x00", "t\x00\x05x" };
  for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i)
    assert(rf_parts_walk(bad[i], collect, &got) == -1);
  assert(rf_parts_walk(NULL, collect, &got) == -1);

  /* A visitor may stop the walk early; its return value propagates. */
  rf_parts_init(&out, flat, sizeof flat);
  (void)rf_parts_add_text(&out, "a");
  (void)rf_parts_add_text(&out, "b");
  got.n = 0;
  assert(rf_parts_walk(flat, stopper, &got) == 1);

  puts("parts encode/decode checks passed");
  return 0;
}