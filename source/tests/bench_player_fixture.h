/* Shared only between the optional benchmark and its offline cache publisher. */
#ifndef RF_BENCH_PLAYER_FIXTURE_H
#define RF_BENCH_PLAYER_FIXTURE_H

#include "media_adapter.h"
#include "store.h"

static inline int bench_publish_file(RFMediaDisk *disk,const RFMediaCopy *copy,const unsigned char *bytes)
{
  /* A prior aborted run can leave this exact copy or its partial append. */
  return rf_media_disk_remove(disk,copy)==RF_MEDIA_OK &&
    rf_media_disk_discard(disk,copy)==RF_MEDIA_OK &&
    rf_media_disk_write(disk,copy,0,bytes,(size_t)copy->bytes)==RF_MEDIA_OK &&
    rf_media_disk_commit(disk,copy)==RF_MEDIA_OK;
}

int rf_bench_publish_podcast(RFStore *,RFMediaDisk *,const char *,const unsigned char *,size_t);
#endif
