#ifndef RF_MEDIA_LANE_H
#define RF_MEDIA_LANE_H

#include "media_worker.h"
#include "media_wire.h"

#define RF_MEDIA_BIT(action) RF_MEDIA_ACTION_BIT(RF_MEDIA_##action)
#define RF_MEDIA_RECORD_LIMIT 2048u

typedef struct RFMediaRecord {
  RFMediaIntent value;
  struct RFMediaRecord *next;
  int offset_verified; /* current worker has checked/recovered this exact offset */
} RFMediaRecord;

typedef struct {
  RFStore db;
  RFMediaStore *store;
  RFMediaDisk *disk;
  RFNoc noc;
  RFMediaRecord *records, **end;
  uint64_t order;
  size_t pending;
  unsigned can_write, can_read;
  RFNocMediaCancelled cancelled;
  void *context;
} RFMediaLane;

RFMediaResult rf_media_record_save(RFMediaLane *, RFMediaRecord *, const RFMediaIntent *);
RFMediaResult rf_media_device_reconcile(RFMediaLane *);
RFMediaResult rf_media_device_forget_job(RFMediaLane *, const RFMediaIntent *);
RFMediaResult rf_media_device_invalidate(RFMediaLane *, const RFMediaCopy *, RFMediaResult);
RFMediaResult rf_media_device_admit(RFMediaLane *, RFMediaIntent *);
RFMediaResult rf_media_device_control(RFMediaLane *, const RFMediaRequest *);
RFMediaResult rf_media_device_step(RFMediaLane *, RFMediaRecord *, int *needs_catalog);
int rf_media_device_active(const RFMediaRecord *);
#endif
