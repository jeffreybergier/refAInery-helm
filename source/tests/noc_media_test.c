#include "noc_media.h"
#include "../deps/stb/stb_image_write.h"
#include "file_handoff.h"
#include "file_stage.h"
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

static void check_staging(void)
{
  char root[]="build/staging-XXXXXX";
  assert(mkdtemp(root));
  const unsigned char bytes[]={0,1,255,0};
  RFFileStage first,second;
  assert(!rf_stage_file(&first,root,"../outside",bytes,sizeof bytes));
  assert(rf_stage_file(&first,root,"same name.pdf",bytes,sizeof bytes));
  assert(rf_stage_file(&second,root,"same name.pdf",bytes,sizeof bytes));
  assert(strcmp(first.path,second.path));
  struct stat st;
  assert(!stat(first.path,&st) && (st.st_mode&0777)==0600);
  unsigned char readback[4];
  FILE *file=fopen(first.path,"rb");
  assert(file && fread(readback,1,4,file)==4 && !memcmp(readback,bytes,4)); fclose(file);
  rf_stage_remove(&first);
  assert(access(first.path,F_OK) && !access(second.path,F_OK));
  rf_stage_prune(root,time(NULL)-60);
  assert(!access(second.path,F_OK));
  rf_stage_prune(root,time(NULL)+60);
  assert(access(second.path,F_OK) && !rmdir(root));
}

static void check_handoff(void)
{
  char name[RF_FILE_NAME];
  const unsigned char pdf[]="%PDF-1.4\n";
  const unsigned char zip[]={'P','K',3,4,0};
  const unsigned char exe[]={0xcf,0xfa,0xed,0xfe,0,0};
  assert(rf_file_name(name,"../dir\\日本語.txt",pdf,sizeof pdf-1));
  assert(!strpbrk(name,"/\\") && strstr(name,"日本語.pdf"));
  assert(rf_file_name(name,"notes.ZIP",zip,sizeof zip) && !strcmp(name,"notes.ZIP"));
  assert(!rf_file_name(name,"notes.zip",exe,sizeof exe));
  assert(!rf_file_name(name,"bad.CoMmAnD ",zip,sizeof zip));
  assert(!rf_file_name(name,"bad.webloc",zip,sizeof zip));
  char long_name[300];
  memset(long_name,'a',sizeof long_name);
  memcpy(long_name+RF_FILE_NAME-9,".command.",9);
  long_name[sizeof long_name-1]=0;
  assert(rf_file_name(name,long_name,zip,sizeof zip) && !strcmp(name+strlen(name)-4,".bin"));
  int w,h,external;
  unsigned char *out;
  assert(!rf_attachment_decode(pdf,sizeof pdf-1,&out,&w,&h,&external) && external && !out);
  assert(!rf_attachment_decode(zip,sizeof zip,&out,&w,&h,&external) && external && !out);
  assert(rf_attachment_decode(png,sizeof png-12,&out,&w,&h,&external) && !external && !out);
  assert(!rf_attachment_decode(png,sizeof png,&out,&w,&h,&external) && !external && out); free(out);
}

/* Check the original in-app preview contract separately from platform routing. */
static const char *preview(const unsigned char *data,size_t n,unsigned char **out,int *w,int *h)
{
  int external;
  const char *error=rf_attachment_decode(data,n,out,w,h,&external);
  return external ? "external" : error;
}

typedef struct { unsigned char *cursor,*end; } CameraBuffer;

static void append_jpeg(void *ctx,void *src,int n)
{
  CameraBuffer *buf=ctx;
  assert(n>=0 && n<=buf->end-buf->cursor);
  memcpy(buf->cursor,src,(size_t)n);
  buf->cursor+=n;
}

static void check_camera(void)
{
  size_t limit=5u*1024*1024;
  unsigned char *rgb=calloc(4032*3024,3),*jpeg=malloc(limit+1),*out;
  assert(rgb && jpeg);
  CameraBuffer buf={jpeg,jpeg+limit};
  int w,h,external;
  /* A highly compressible grayscale photo would exceed the portable decoder's
   * working memory. The next normal photo must still preview. */
  assert(stbi_write_jpg_to_func(append_jpeg,&buf,6000,5000,1,rgb,85));
  assert(!rf_attachment_decode(jpeg,(size_t)(buf.cursor-jpeg),&out,&w,&h,&external) && external && !out);
  buf.cursor=jpeg;
  assert(stbi_write_jpg_to_func(append_jpeg,&buf,4032,3024,3,rgb,85));
  unsigned char *end=buf.cursor;
  free(rgb);
  assert(!preview(jpeg,(size_t)(end-jpeg),&out,&w,&h) && w==2048 && h==1536);
  free(out);
  /* JPEG permits repeated FF fill bytes before the end marker. */
  memset(end-1,255,(size_t)(jpeg+limit-end));
  jpeg[limit-1]=217;
  assert(!preview(jpeg,limit,&out,&w,&h) && out); free(out);
  jpeg[limit-1]=255; jpeg[limit]=217;
  assert(!rf_attachment_decode(jpeg,limit+1,&out,&w,&h,&external) && external && !out);
  free(jpeg);
}

static void check_attachment(void)
{
  int w,h;
  unsigned char *out;
  const unsigned char le[]={255,254,'A',0,13,0,10,0,0x3d,0xd8,0,0xde};
  const unsigned char be[]={254,255,0x30,0x42};
  const unsigned char html[]="\xef\xbb\xbf<script>\t&";
  assert(!preview(le,sizeof le,&out,&w,&h) && !w && !strcmp((char *)out,"A\n😀")); free(out);
  assert(!preview(be,sizeof be,&out,&w,&h) && !strcmp((char *)out,"あ")); free(out);
  assert(!preview(html,sizeof html-1,&out,&w,&h) && !strcmp((char *)out,"<script>\t&")); free(out);
  assert(!preview(NULL,0,&out,&w,&h) && !*out); free(out);
  assert(preview(le,sizeof le-2,&out,&w,&h) && !out);
  assert(preview((const unsigned char *)"x\0y",3,&out,&w,&h) && !out);
  assert(preview((const unsigned char *)"\xc0\xaf",2,&out,&w,&h) && !out);
  assert(!preview(png,sizeof png,&out,&w,&h) && w==4 && h==4); free(out);
  size_t cap=512*1024;
  unsigned char *large=malloc(cap+1); memset(large,'z',cap+1);
  int external;
  assert(!preview(large,cap,&out,&w,&h) && strlen((char *)out)==cap); free(out);
  assert(!rf_attachment_decode(large,cap+1,&out,&w,&h,&external) && external && !out); free(large);
  cap=25*1024*1024;
  large=calloc(cap+1,1);
  assert(!rf_attachment_decode(large,cap,&out,&w,&h,&external) && external && !out);
  assert(rf_attachment_decode(large,cap+1,&out,&w,&h,&external) && !external && !out); free(large);
  check_camera();
}

int main(void)
{
  check_staging();
  check_handoff();
  check_attachment();
  unsigned char *rgba = NULL;
  int w = 0, h = 0;
  assert(!rf_image_decode(png,sizeof png,15,2,&rgba,&w,&h) && !rgba);
  assert(rf_image_decode(png,sizeof png,16,2,&rgba,&w,&h) && w==2 && h==2); free(rgba);
  assert(rf_image_decode(png,sizeof png,16,128,&rgba,&w,&h) && w==4 && h==4); free(rgba);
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
      assert(preview(encoded,n,&rgba,&w,&h) && !rgba);
      assert(rf_media_decode(encoded,n,384*384,&rgba,&w,&h));
    } else assert(!preview(encoded,n,&rgba,&w,&h));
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