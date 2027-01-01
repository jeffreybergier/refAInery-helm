/* Included by media_worker.c. Only the worker accesses SQLite and decodes
 * pixels. Background sync never occupies a foreground result slot. */
#include "image_pipeline.h"

static void artwork_counts(Engine *e)
{
  RFArtworkCounts counts={0};
  int ok=rf_art_counts(&e->lane.db,&counts);
  RFMediaWorker *w=e->owner;
  SDL_LockMutex(w->mutex);
  w->status.artwork=counts;
  w->status.artwork_error=!ok;
  SDL_UnlockMutex(w->mutex);
}

static int artwork_decode(const unsigned char *bytes,size_t n,ArtSlot *art)
{
  if (n<=RF_MEDIA_PAGE_BYTES && rf_media_decode(bytes,n,512u*512u,&art->rgba,&art->width,&art->height) &&
      art->width<=512 && art->height<=512) return 1;
  free(art->rgba);
  art->rgba=NULL; art->width=art->height=0;
  return 0;
}

/* Leave normal 320x180 thumbnails intact. For larger covers one box-filter
 * pass suffices; write behind the read cursor without a second allocation. */
void rf_media_thumbnail(unsigned char *rgba,int *width,int *height)
{
  int w=*width,h=*height;
  if (w*h<=RF_MEDIA_ARTWORK_PIXELS) return;
  unsigned char *out=rgba;
  for (int y=0;y<h;y+=2) {
    const unsigned char *a=rgba+y*w*4,*b=y+1<h ? a+w*4 : a;
    for (int x=0;x<w;x+=2) {
      int right=x+1<w ? x+1 : x;
      for (int c=0;c<4;c++)
        *out++=(unsigned char)((a[4*x+c]+a[4*right+c]+b[4*x+c]+b[4*right+c]+2)/4);
    }
  }
  *width=(w+1)/2;
  *height=(h+1)/2;
}

static RFMediaResult artwork_download(Engine *e,ArtSlot *art,const RFAsset *key,int listed)
{
  char path[160];
  snprintf(path,sizeof path,"/api/rec/artwork?id=%s",art->key.id);
  unsigned char *bytes=malloc(RF_MEDIA_PAGE_BYTES);
  if (!bytes) return RF_MEDIA_NOMEM;
  RFNocMediaResponse response={0};
  int ok=rf_noc_media_get(&e->lane.noc,path,NULL,NULL,bytes,RF_MEDIA_PAGE_BYTES,&response,cancelled,e->owner);
  RFMediaResult r=rf_media_wire_http(ok,response.status);
  if (ok && response.status==200) {
    char length[32]; snprintf(length,sizeof length,"%zu",response.length);
    int png=!strcmp(response.content_type,"image/png") && response.length>=8 && !memcmp(bytes,"\x89PNG\r\n\x1a\n",8);
    int jpeg=!strcmp(response.content_type,"image/jpeg") && response.length>=2 && bytes[0]==0xff && bytes[1]==0xd8;
    r=RF_MEDIA_CORRUPT;
    if ((png || jpeg) && !strcmp(length,response.content_length) && artwork_decode(bytes,response.length,art)) {
      r=RF_MEDIA_OK;
      /* Unlisted, explicitly resolved items have no persistent grant. */
      if (listed) {
        free(art->rgba); art->rgba=NULL;
        RFStore *db=&e->lane.db;
        int64_t due=0;
        if (!rf_art_due(db,key,&due) || !rf_asset_save(db,key,(const char *)bytes,response.length,time(NULL),RF_VISUAL_BYTES) ||
            !rf_image_prepare(db,key)) r=RF_MEDIA_IO;
      }
    }
  }
  free(bytes);
  return r;
}

static RFMediaResult artwork(Engine *e,ArtSlot *art,int background)
{
  if (!active(e->owner)) return RF_MEDIA_OFFLINE;
  if (e->lane.access!=RF_ACCESS_CONFIRMED) return RF_MEDIA_DENIED;
  if (!rf_media_wire_key(&art->key,"rca_")) return RF_MEDIA_INVALID;
  RFAsset key={.kind=RF_VISUAL,.part=RF_ART_PART};
  strcpy(key.event,art->key.id); /* wire IDs are limited to 128 bytes */
  RFStore *db=&e->lane.db;
  if (!background && rf_image_load(db,&key,&art->rgba,&art->width,&art->height)) return RF_MEDIA_OK;
  if (art->local_only) return RF_MEDIA_MISSING;
  if (rf_image_stored(db,&key)) {
    if (background && rf_image_prepare(db,&key)) { (void)rf_asset_defer(db,&key,-1); return RF_MEDIA_OK; }
    if (background) (void)rf_asset_defer(db,&key,time(NULL)+300);
    return RF_MEDIA_IO;
  }
  if (e->connection!=RF_MEDIA_CURRENT) return RF_MEDIA_OFFLINE;
  int64_t retry=0;
  int listed=background || rf_art_due(db,&key,&retry);
  if (listed && retry>time(NULL)) return RF_MEDIA_BUSY;
  RFMediaResult r=artwork_download(e,art,&key,listed);
  /* Persist the retry deadline even for a denial: a subsequent catalog
   * request may restore access without restoring this particular image. */
  if (listed && r!=RF_MEDIA_OK && active(e->owner))
    (void)rf_asset_defer(db,&key,time(NULL)+300);
  if (r==RF_MEDIA_DENIED) {
    set_access(e,RF_ACCESS_REJECTED);
    e->need_catalog=1;
  }
  if (!background) artwork_counts(e);
  if (r==RF_MEDIA_OK && listed && !background && !rf_image_load(db,&key,&art->rgba,&art->width,&art->height))
    return RF_MEDIA_IO;
  return r;
}

/* Called only from the remote lane's idle path, one bounded raster per turn. */
static int artwork_prefetch(Engine *e)
{
  uint32_t now=SDL_GetTicks();
  if (!SDL_TICKS_PASSED(now,e->art_at)) return 0;
  RFAsset next;
  if (!rf_art_next(&e->lane.db,time(NULL),&next)) {
    if (e->art_dirty) artwork_counts(e);
    e->art_dirty=0;
    e->art_at=now+1000u;
    return 0;
  }
  ArtSlot art={0};
  rf_media_wire_set_key(&art.key,next.event);
  RFMediaResult r=artwork(e,&art,1);
  free(art.rgba);
  if (r!=RF_MEDIA_OK) e->art_at=SDL_GetTicks()+200u;
  e->art_dirty=1;
  if (SDL_TICKS_PASSED(now,e->art_count_at)) {
    artwork_counts(e);
    e->art_count_at=now+500u;
  }
  return 1;
}
