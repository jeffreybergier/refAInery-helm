#include "noc_media.h"
#include "noc_media_path.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 4x4 opaque PNG, same byte sequence the NOC fixture serves. */
static const unsigned char png[] = {
  0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
  0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04,
  0x08, 0x06, 0x00, 0x00, 0x00, 0xa9, 0xf1, 0x9e, 0x7e, 0x00, 0x00, 0x00,
  0x12, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xb8, 0xd6, 0x69, 0xf7,
  0x1f, 0x19, 0x33, 0x90, 0x2e, 0x00, 0x00, 0x8a, 0x8f, 0x29, 0xc1, 0x12,
  0x1f, 0x33, 0xe6, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae,
  0x42, 0x60, 0x82,
};

static void check_attachment(void)
{
  int w,h;
  unsigned char *out;
  const unsigned char le[]={255,254,'A',0,13,0,10,0,0x3d,0xd8,0,0xde};
  const unsigned char be[]={254,255,0x30,0x42};
  const unsigned char html[]="\xef\xbb\xbf<script>\t&";
  assert(!rf_attachment_decode(le,sizeof le,&out,&w,&h) && !w && !strcmp((char *)out,"A\n😀")); free(out);
  assert(!rf_attachment_decode(be,sizeof be,&out,&w,&h) && !strcmp((char *)out,"あ")); free(out);
  assert(!rf_attachment_decode(html,sizeof html-1,&out,&w,&h) && !strcmp((char *)out,"<script>\t&")); free(out);
  assert(!rf_attachment_decode(NULL,0,&out,&w,&h) && !*out); free(out);
  assert(rf_attachment_decode(le,sizeof le-2,&out,&w,&h) && !out);
  assert(rf_attachment_decode((const unsigned char *)"%PDF-1.3",8,&out,&w,&h) && !out);
  assert(rf_attachment_decode((const unsigned char *)"x\0y",3,&out,&w,&h) && !out);
  assert(rf_attachment_decode((const unsigned char *)"\xc0\xaf",2,&out,&w,&h) && !out);
  assert(rf_attachment_decode(png,sizeof png-12,&out,&w,&h) && !out);
  assert(!rf_attachment_decode(png,sizeof png,&out,&w,&h) && w==4 && h==4); free(out);
  size_t cap=4194304;
  unsigned char *large=malloc(cap+1); memset(large,'z',cap+1);
  assert(!rf_attachment_decode(large,cap,&out,&w,&h) && strlen((char *)out)==cap); free(out);
  assert(rf_attachment_decode(large,cap+1,&out,&w,&h) && !out); free(large);
}

int main(void)
{
  check_attachment();
  unsigned char *rgba = NULL;
  int w = 0, h = 0;
  assert(rf_media_decode(png, sizeof png, 1024 * 1024, &rgba, &w, &h) == 1);
  assert(w == 4 && h == 4 && rgba);
  assert(rgba[0] == 0xd6 && rgba[1] == 0x89 && rgba[2] == 0x3e && rgba[3] == 0xff);
  free(rgba);
  w=256; h=512;
  rgba=malloc((size_t)w*h*4);
  assert(rgba);
  memset(rgba,127,(size_t)w*h*4);
  rf_pack_thumbnail(rgba,&w,&h);
  assert(w==64 && h==128 && rgba[4*w*h-1]==127);
  free(rgba);

  for (int alpha=0;alpha<=1;++alpha) {
    w=1024; h=768;
    rgba=malloc((size_t)w*h*4);
    assert(rgba);
    memset(rgba,125,(size_t)w*h*4);
    for (int i=0;i<w*h;++i) rgba[i*4+3]=alpha ? 80 : 255;
    rf_chat_thumbnail(rgba,&w,&h);
    size_t n=0;
    unsigned char *encoded=rf_thumbnail_encode(rgba,w,h,&n);
    assert(encoded && n && n<=RF_THUMB_MAX && w==384 && h==288);
    free(rgba);
    if (alpha) { /* Chat thumbnails also use TGA, not a mail format. */
      assert(rf_attachment_decode(encoded,n,&rgba,&w,&h) && !rgba);
      assert(rf_media_decode(encoded,n,384*384,&rgba,&w,&h));
    } else assert(!rf_attachment_decode(encoded,n,&rgba,&w,&h));
    assert(w==384 && h==288 && abs(rgba[0]-125)<=2 && rgba[3]==(alpha ? 80 : 255));
    free(encoded); free(rgba);
    assert(!rf_thumbnail_encode(png,385,1,&n) && !n);
  }

  /* Read dimensions without allocating pixels, including on 32-bit builds. */
  assert(rf_media_pixels(png, sizeof png) == 16);
  assert(!rf_media_pixels(png, 4));
  /* Bounded memory: a 4x4 image exceeds a 15-pixel budget. */
  assert(rf_media_decode(png, sizeof png, 15, &rgba, &w, &h) == 0 && !rgba);

  /* Garbage and empty input never decode. */
  static const char garbage[] = "not an image at all";
  assert(rf_media_decode((const unsigned char *)garbage, sizeof garbage,
                         1024 * 1024, &rgba, &w, &h) == 0 && !rgba);
  assert(rf_media_decode(NULL, 0, 1024, &rgba, &w, &h) == 0);

  char path[128];
  assert(rf_media_path(path, sizeof path, "!helm:fixture.test", "$helm-test", 1));
  assert(!strcmp(path, "/api/mess/media?id=%21helm%3Afixture.test&event=%24helm-test&part=1"));
  assert(rf_media_path(path, sizeof path, "!r", "$e", -1));
  assert(!strcmp(path, "/api/mess/media?id=%21r&event=%24e"));
  assert(!rf_media_path(path, 24, "!r", "$e", 1));
  assert(!rf_media_path(path, sizeof path, "!r", "$e", 64));

  puts("media decode and request path checks passed");
  return 0;
}