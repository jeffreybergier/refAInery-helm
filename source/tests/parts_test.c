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

typedef struct { RFArtworkPart parts[20]; unsigned n; } ArtWalkStore;

static int art_walk(const RFArtworkPart *part, void *ctx)
{
  ArtWalkStore *store = ctx;
  if (store->n < sizeof store->parts / sizeof store->parts[0])
    store->parts[store->n] = *part;
  store->n++;
  return 0;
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

  /* Artwork cache keys join thread, event and part with 0x1F and match on
   * the (thread, event) prefix; the separator keeps matching unambiguous. */
  char key[64];
  assert(rf_media_key_of(key, sizeof key, "!room:fixture", "$event-1", 3) == 0);
  assert(!strcmp(key, "!room:fixture\x1f" "$event-1\x1f" "3"));
  assert(rf_media_key_match(key, "!room:fixture", "$event-1"));
  /* The standalone-media key (part -1) matches the same pair. */
  assert(rf_media_key_of(key, sizeof key, "!room:fixture", "$event-1", -1) == 0);
  assert(rf_media_key_match(key, "!room:fixture", "$event-1"));
  /* A different thread or event never matches. */
  assert(!rf_media_key_match(key, "!other:fixture", "$event-1"));
  assert(!rf_media_key_match(key, "!room:fixture", "$event-2"));
  /* Prefix ids do not cross-match: the separator terminates each field. */
  assert(!rf_media_key_match(key, "!room:fixture", "$event-11"));
  assert(!rf_media_key_match(key, "!room:fixture", "$event"));
  assert(!rf_media_key_match(key, "!room:fixtur", "$event-1"));
  assert(!rf_media_key_match(key, "!room:fixturex", "$event-1"));
  /* Truncated output is refused. */
  char tiny_key[8];
  assert(rf_media_key_of(tiny_key, sizeof tiny_key, "!room", "$event", 1) == -1);

  /* ---- compose artwork selection (the NOC `artwork` send array) ---- */
  char art[512];
  RFArtworkOut ao;
  rf_artwork_init(&ao, art, sizeof art);
  assert(!art[0] && ao.count == 0);
  assert(rf_artwork_add_sticker(&ao, "sticker-12345", "sticker_a") == 0);
  assert(rf_artwork_add_emoji(&ao, "emoji-AbC123", "emoji_party", 4) == 0);
  assert(rf_artwork_add_emoji(&ao, "emoji-AbC123", "emoji_cake", 9) == 0);
  assert(ao.count == 3);

  ArtWalkStore ag = { { 0 }, 0 };
  assert(rf_artwork_walk(art, art_walk, &ag) == 0);
  assert(ag.n == 3);
  assert(ag.parts[0].kind == 's' && ag.parts[0].plen == 13 &&
         !memcmp(ag.parts[0].pack, "sticker-12345", 13) &&
         ag.parts[0].alen == 9 && !memcmp(ag.parts[0].asset, "sticker_a", 9) &&
         !ag.parts[0].has_at);
  assert(ag.parts[1].kind == 'i' && ag.parts[1].has_at && ag.parts[1].at == 4 &&
         !memcmp(ag.parts[1].pack, "emoji-AbC123", 12));
  assert(ag.parts[2].has_at && ag.parts[2].at == 9);

  /* An empty stream walks clean and validates as "no artwork". */
  rf_artwork_init(&ao, art, sizeof art);
  ag.n = 0;
  assert(rf_artwork_walk(art, art_walk, &ag) == 0 && ag.n == 0);
  assert(rf_artwork_validate(art, "", 0) == -1);

  /* Overflow past the 16-entry cap is refused and leaves the stream intact. */
  rf_artwork_init(&ao, art, sizeof art);
  for (unsigned i = 0; i < RF_ARTWORK_MAX; ++i) {
    char pack[16];
    (void)snprintf(pack, sizeof pack, "emoji-e%u", i);
    assert(rf_artwork_add_emoji(&ao, pack, "a", i) == 0);
  }
  assert(ao.count == RF_ARTWORK_MAX);
  assert(rf_artwork_add_emoji(&ao, "emoji-z", "a", 0) == -1);

  /* A buffer too small for an entry is skipped, not truncated. */
  char tiny_art[8];
  RFArtworkOut small_ao;
  rf_artwork_init(&small_ao, tiny_art, sizeof tiny_art);
  assert(rf_artwork_add_sticker(&small_ao, "sticker-1", "asset") == -1);
  assert(small_ao.buf[small_ao.used] == 0);

  /* Malformed artwork streams are rejected by the walker. */
  static const char *const bad_art[] = {
    "\x1f", "s", "i", "s" "\x00", "s" "\x02" "ab", "s" "\x02" "ab" "\x00",
  };
  for (size_t i = 0; i < sizeof bad_art / sizeof bad_art[0]; ++i) {
    ag.n = 0;
    assert(rf_artwork_walk(bad_art[i], art_walk, &ag) == -1);
  }
  assert(rf_artwork_walk(NULL, art_walk, &ag) == -1);

  {
    char flat[256]; RFArtworkOut out;
    rf_artwork_init(&out,flat,sizeof flat);
    assert(!rf_artwork_add_sticker(&out,"emoji-abc","bear"));
    assert(!rf_artwork_validate(flat,"",0));
    assert(rf_artwork_validate(flat,"x",1)==-1);
  }
  {
    RFArtChoice tokens[]={{"emoji-a","grin",8},{"emoji-a","bear",11}};
    char flat[256], text[128], json[256]; RFArtworkOut out;
    rf_artwork_init(&out,flat,sizeof flat);
    rf_compose_resolve("◆🎉◆◆雪",tokens,2,text,sizeof text,&out);
    assert(!strcmp(text,"◆🎉雪"));
    assert(!rf_artwork_json(json,sizeof json,flat));
    assert(!strcmp(json,"[{\"pack\":\"emoji-a\",\"asset\":\"grin\",\"at\":3},{\"pack\":\"emoji-a\",\"asset\":\"bear\",\"at\":3}]"));
  }
  /* rf_artwork_validate mirrors the NOC send contract. */
  {
    char s[128];
    RFArtworkOut vo;
    /* A valid standalone sticker: one entry, empty text. */
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_sticker(&vo, "sticker-9", "a1") == 0);
    assert(rf_artwork_validate(s, "", 0) == 0);
    /* A sticker with text, or mixed with anything, is refused. */
    assert(rf_artwork_validate(s, "hi", 2) == -1);
    assert(rf_artwork_add_sticker(&vo, "sticker-9", "a2") == 0);
    assert(rf_artwork_validate(s, "", 0) == -1);
    /* Valid inline emoji with in-range, non-decreasing offsets. */
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_emoji(&vo, "emoji-x1", "e1", 0) == 0);
    assert(rf_artwork_add_emoji(&vo, "emoji-x1", "e2", 3) == 0);
    assert(rf_artwork_validate(s, "abc\u00e9", 5) == 0);
    /* Offsets that decrease, exceed the text, or split a character fail. */
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_emoji(&vo, "emoji-x1", "e1", 5) == 0);
    assert(rf_artwork_add_emoji(&vo, "emoji-x1", "e2", 4) == 0);
    assert(rf_artwork_validate(s, "abc", 3) == -1);
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_emoji(&vo, "emoji-x1", "e1", 9) == 0);
    assert(rf_artwork_validate(s, "abc", 3) == -1);
    /* An offset inside a surrogate pair is not a boundary; after it is. */
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_emoji(&vo, "emoji-x1", "e1", 1) == 0);
    assert(rf_artwork_validate(s, "\xf0\x9f\x8e\x89", 4) == -1); /* inside the pair */
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_emoji(&vo, "emoji-x1", "e1", 2) == 0);
    assert(rf_artwork_validate(s, "\xf0\x9f\x8e\x89", 4) == 0);  /* after the pair */
    /* Bad pack or asset ids are refused. */
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_sticker(&vo, "sticker-", "a1") == 0);   /* no digits */
    assert(rf_artwork_validate(s, "", 0) == -1);
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_sticker(&vo, "sticker-1", "bad asset!") == 0);
    assert(rf_artwork_validate(s, "", 0) == -1);
  }

  /* UTF-16 length counts surrogate pairs as two units and rejects bad UTF-8. */
  assert(rf_utf16_len("abc", 3) == 3);
  assert(rf_utf16_len("\xc3\xa9", 2) == 1);            /* \u00e9 */
  assert(rf_utf16_len("\xf0\x9f\x8e\x89", 4) == 2);    /* surrogate pair */
  assert(rf_utf16_len("\xff", 1) == (size_t)-1);
  assert(rf_utf16_len("\xc3", 1) == (size_t)-1);       /* truncated */
  assert(rf_utf16_boundary("abc", 3, 0) && rf_utf16_boundary("abc", 3, 3));
  assert(!rf_utf16_boundary("abc", 3, 4));
  assert(rf_utf16_boundary("\xf0\x9f\x8e\x89x", 5, 2)); /* after the pair */
  assert(!rf_utf16_boundary("\xf0\x9f\x8e\x89x", 5, 1)); /* inside the pair */

  /* rf_artwork_json builds the wire array; ids need no escaping. */
  {
    char js[512];
    char s[128];
    RFArtworkOut vo;
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_sticker(&vo, "sticker-12345", "sticker_a") == 0);
    assert(rf_artwork_json(js, sizeof js, s) == 0);
    assert(!strcmp(js, "[{\"pack\":\"sticker-12345\",\"asset\":\"sticker_a\"}]"));

    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_emoji(&vo, "emoji-x1", "e1", 0) == 0);
    assert(rf_artwork_add_emoji(&vo, "emoji-x1", "e2", 3) == 0);
    assert(rf_artwork_json(js, sizeof js, s) == 0);
    assert(!strcmp(js,
      "[{\"pack\":\"emoji-x1\",\"asset\":\"e1\",\"at\":0},"
      "{\"pack\":\"emoji-x1\",\"asset\":\"e2\",\"at\":3}]"));

    /* An empty stream yields an empty array; a malformed one is refused. */
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_json(js, sizeof js, s) == 0 && !strcmp(js, "[]"));
    assert(rf_artwork_json(js, sizeof js, "\x1f") == -1);
    /* A too-small buffer is refused. */
    char tiny_js[8];
    rf_artwork_init(&vo, s, sizeof s);
    assert(rf_artwork_add_sticker(&vo, "sticker-12345", "sticker_a") == 0);
    assert(rf_artwork_json(tiny_js, sizeof tiny_js, s) == -1);
  }

  /* ---- Inline-emoji placeholder matching (rich compose) ---- */
  {
    unsigned number = 0;
    assert(rf_art_token_match("[LINE emoji 1] x", &number) == 14);
    assert(number == 1);
    assert(rf_art_token_match("[LINE emoji 42]", &number) == 15);
    assert(number == 42);
    assert(rf_art_token_match("[LINE emoji ]", &number) == 0);  /* no digits */
    assert(rf_art_token_match("[LINE emoji 1", &number) == 0);  /* no close */
    assert(rf_art_token_match("LINE emoji 1]", &number) == 0);  /* no prefix */
    assert(rf_art_token_match("[LINE emoji 0]", &number) == 0); /* n < 1 */
    assert(rf_art_token_match("[line emoji 1]", &number) == 0); /* case */
    assert(rf_art_token_match("[LINE emoji 12x]", &number) == 0);
  }

  /* One emoji with text around it: the placeholder is stripped, the literal
   * text is kept, and the offset is the UTF-16 length of the stripped text so
   * far. The result must satisfy the send-contract validator. */
  {
    char text[64], art[128];
    RFArtChoice choices[1] = { { "emoji-helm", "grin", 0 } };
    RFArtworkOut ao;
    rf_artwork_init(&ao, art, sizeof art);
    rf_compose_resolve("Hi [LINE emoji 1]!", choices, 1, text, sizeof text, &ao);
    assert(!strcmp(text, "Hi !"));
    ArtWalkStore walk = { 0 };
    assert(rf_artwork_walk(art, art_walk, &walk) == 0);
    assert(walk.n == 1);
    assert(walk.parts[0].kind == 'i' && walk.parts[0].has_at);
    assert(walk.parts[0].at == 3);
    assert(walk.parts[0].plen == strlen("emoji-helm") &&
           !memcmp(walk.parts[0].pack, "emoji-helm", walk.parts[0].plen));
    assert(walk.parts[0].alen == strlen("grin") &&
           !memcmp(walk.parts[0].asset, "grin", walk.parts[0].alen));
    assert(rf_artwork_validate(art, text, strlen(text)) == 0);
  }

  /* A placeholder with no recorded choice is kept as literal text and yields
   * no artwork. */
  {
    char text[64], art[128];
    RFArtChoice choices[1] = { { "emoji-1", "a", 0 } };
    RFArtworkOut ao;
    rf_artwork_init(&ao, art, sizeof art);
    rf_compose_resolve("A[LINE emoji 9]B", choices, 1, text, sizeof text, &ao);
    assert(!strcmp(text, "A[LINE emoji 9]B"));
    assert(!art[0]);
  }

  /* Two emoji keep non-decreasing offsets in the stripped text, and the whole
   * selection validates. */
  {
    char text[64], art[256];
    RFArtChoice choices[2] = { { "emoji-1", "a", 0 }, { "emoji-2", "b", 0 } };
    RFArtworkOut ao;
    rf_artwork_init(&ao, art, sizeof art);
    rf_compose_resolve("x [LINE emoji 1] y [LINE emoji 2] z", choices, 2,
                       text, sizeof text, &ao);
    assert(!strcmp(text, "x  y  z"));
    ArtWalkStore walk = { 0 };
    assert(rf_artwork_walk(art, art_walk, &walk) == 0);
    assert(walk.n == 2);
    assert(walk.parts[0].kind == 'i' && walk.parts[0].at == 2);
    assert(walk.parts[1].kind == 'i' && walk.parts[1].at == 5);
    assert(rf_artwork_validate(art, text, strlen(text)) == 0);
  }

  /* A non-BMP character before a placeholder counts as two UTF-16 code units,
   * not four bytes. */
  {
    char text[64], art[128];
    RFArtChoice choices[1] = { { "emoji-1", "a", 0 } };
    RFArtworkOut ao;
    rf_artwork_init(&ao, art, sizeof art);
    rf_compose_resolve("\xf0\x9f\x8e\x89[LINE emoji 1]", choices, 1, text,
                       sizeof text, &ao);
    ArtWalkStore walk = { 0 };
    assert(rf_artwork_walk(art, art_walk, &walk) == 0);
    assert(walk.n == 1);
    assert(walk.parts[0].at == 2);
    assert(rf_artwork_validate(art, text, strlen(text)) == 0);
  }

  /* A draft with no placeholders resolves to itself and no artwork. */
  {
    char text[64], art[128];
    RFArtChoice choices[1] = { { "emoji-1", "a", 0 } };
    RFArtworkOut ao;
    rf_artwork_init(&ao, art, sizeof art);
    rf_compose_resolve("plain text", choices, 1, text, sizeof text, &ao);
    assert(!strcmp(text, "plain text"));
    assert(!art[0]);
  }

  /* LINE pack preview keys: encode, detect and parse. The event rides the
   * worker media rings as (room, event, 0); message events never match the
   * "pack:" prefix, so the two request kinds cannot collide. */
  {
    char event[RF_PACK_MEDIA_EVENT_SIZE];
    size_t plen;
    const char *asset;
    assert(rf_pack_media_event_of(event, sizeof event, "sticker-42",
                                  "sticker_heart") == 0);
    assert(!strcmp(event, "pack:sticker-42/sticker_heart"));
    assert(rf_pack_media_event_is(event));
    assert(!rf_pack_media_event_is("$helm-multi"));
    assert(!rf_pack_media_event_is("pack"));
    assert(!rf_pack_media_event_is(NULL));
    /* Parse bounds the pack by length (it is not NUL-terminated inside the
     * event) and hands back the NUL-terminated asset tail. */
    assert(rf_pack_media_event_parse(event, &plen, &asset) == 0);
    assert(plen == 10 && !memcmp(event + 5, "sticker-42", plen));
    assert(!strcmp(asset, "sticker_heart"));
    /* Empty ids and oversized events are refused. */
    assert(rf_pack_media_event_of(event, sizeof event, "", "a") == -1);
    assert(rf_pack_media_event_of(event, sizeof event, "p", "") == -1);
    assert(rf_pack_media_event_of(event, 8, "sticker-42", "sticker_heart") == -1);
    assert(rf_pack_media_event_of(NULL, 0, "p", "a") == -1);
    /* Malformed events never parse. */
    assert(rf_pack_media_event_parse("pack:", &plen, &asset) == -1);
    assert(rf_pack_media_event_parse("pack:/a", &plen, &asset) == -1);
    assert(rf_pack_media_event_parse("pack:p/", &plen, &asset) == -1);
    assert(rf_pack_media_event_parse("pack:p", &plen, &asset) == -1);
    assert(rf_pack_media_event_parse("$helm-x", &plen, &asset) == -1);
    assert(rf_pack_media_event_parse(NULL, &plen, &asset) == -1);
    /* Worst-case ids (store.h: RF_PACK_ID_SIZE 80 / RF_ASSET_ID_SIZE 136,
     * NUL included) still fit the ring's 512-byte event field. */
    {
      char big_pack[80], big_asset[136];
      memset(big_pack, 'p', sizeof big_pack - 1);
      big_pack[sizeof big_pack - 1] = 0;
      memset(big_asset, 'a', sizeof big_asset - 1);
      big_asset[sizeof big_asset - 1] = 0;
      assert(rf_pack_media_event_of(event, sizeof event, big_pack,
                                    big_asset) == 0);
      assert(strlen(event) < 512);
      assert(rf_pack_media_event_parse(event, &plen, &asset) == 0);
      assert(plen == sizeof big_pack - 1);
      assert(!memcmp(event + 5, big_pack, plen) && !strcmp(asset, big_asset));
    }
  }

  puts("parts encode/decode checks passed");
  return 0;
}