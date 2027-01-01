#ifndef RF_IMAGE_PIPELINE_H
#define RF_IMAGE_PIPELINE_H
#include "noc_assets.h"
#include "noc_media.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Treat storage errors as unknown, never as permission to redownload. */
static inline int rf_image_stored(RFStore *db,const RFAsset *key)
{
  sqlite3_stmt *q=NULL;
  int stored=1;
  if (sqlite3_prepare_v2(db->db,"SELECT content IS NOT NULL FROM noc_assets WHERE room=?1 AND event=?2 AND part=?3",-1,&q,NULL)==SQLITE_OK &&
      sqlite3_bind_text(q,1,key->room,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_bind_text(q,2,key->event,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_int(q,3,key->part)==SQLITE_OK) {
    int rc=sqlite3_step(q);
    if (rc==SQLITE_ROW) stored=sqlite3_column_int(q,0);
    else if (rc==SQLITE_DONE) stored=0;
  }
  sqlite3_finalize(q);
  return stored;
}

/* Consumer-independent recipes. A suitable original is its own variant.
 * A wide video keeps its 320x180 resolution; square covers fit 256x256. */
static inline int rf_image_recipe(int role,const unsigned char *src,size_t n,
                                  unsigned char **encoded,size_t *length)
{
  *encoded=NULL; *length=0;
  int edge=role==RF_VARIANT_LIST ? RF_POD_EDGE : role==RF_VARIANT_VIDEO ? 320 : RF_CHAT_EDGE;
  size_t limit=role==RF_VARIANT_VIDEO ? 512u*512u : RF_DECODE_BYTES/4;
  int w=0,h=0;
  unsigned char *rgba=NULL;
  if (!rf_image_decode(src,n,limit,edge,&rgba,&w,&h)) return 0;
  if (role==RF_VARIANT_VIDEO && w*h>256*256) {
    free(rgba);
    if (!rf_image_decode(src,n,limit,256,&rgba,&w,&h)) return 0;
  }
  int scaled=(size_t)w*h!=rf_media_pixels(src,n);
  if (scaled) *encoded=rf_thumbnail_encode(rgba,w,h,length);
  free(rgba);
  return !scaled || *encoded!=NULL;
}

/* The only prepared-raster read path. Promotion executes the same durable
 * ticket as idle backfill. Discard transient pixels; publish only after a
 * successful compare-and-commit and reread via the original asset key. */
// @relation(RF-SW-HELM-IMG-002, scope=line, role=Implementation)
static inline char *rf_image_ready(RFStore *db,const RFAsset *key,int64_t now,size_t *size,int64_t *ticket)
{
  int role=0,ready=0;
  char *data=rf_variant_read(db,key,now,size,ticket,&role,&ready);
  if (!data || ready) return data;
  unsigned char *encoded=NULL;
  size_t length=0;
  int ok=rf_image_recipe(role,(unsigned char *)data,*size,&encoded,&length);
  free(data);
  if (ok) ok=rf_variant_finish(db,*ticket,encoded,length);
  else rf_variant_retry(db,*ticket,1);
  free(encoded);
  if (!ok) { *size=0; return NULL; }
  data=rf_variant_read(db,key,0,size,ticket,&role,&ready);
  if (ready) return data;
  free(data); *size=0;
  return NULL;
}

static inline int rf_image_prepare(RFStore *db,const RFAsset *key)
{
  int64_t ticket;
  size_t size;
  char *data=rf_image_ready(db,key,0,&size,&ticket);
  if (!data) return 0;
  free(data);
  return 1;
}

static inline int rf_image_load(RFStore *db,const RFAsset *key,unsigned char **rgba,int *w,int *h)
{
  *rgba=NULL;
  for (int pass=0;pass<2;++pass) {
    int64_t ticket;
    size_t size;
    char *data=rf_image_ready(db,key,time(NULL),&size,&ticket);
    if (!data) return 0;
    int ok=rf_media_decode((unsigned char *)data,size,RF_CHAT_EDGE*RF_CHAT_EDGE,rgba,w,h);
    free(data);
    if (ok) return 1;
    rf_variant_retry(db,ticket,pass);
  }
  return 0;
}
#endif
