#ifndef RF_MEDIA_WIRE_H
#define RF_MEDIA_WIRE_H

#include "media_store.h"
#include "noc_transport.h"
#include <cJSON.h>

#define RF_MEDIA_WIRE_BYTES UINT64_C(9007199254740991)
#define RF_MEDIA_PAGE_BYTES (256u * 1024u)

typedef struct {
  uint64_t version, epoch;
  RFMediaKey job;
} RFMediaReceipt;

int rf_media_wire_id(const char *id, const char *prefix);
int rf_media_wire_key(const RFMediaKey *, const char *prefix);
void rf_media_wire_set_key(RFMediaKey *, const char *);
int rf_media_wire_copy(const RFMediaCopy *);
int rf_media_wire_copy_equal(const RFMediaCopy *, const RFMediaCopy *);
int rf_media_wire_basis(const char *, uint64_t *, uint64_t *);
int rf_media_wire_uint(const cJSON *, uint64_t *);
int rf_media_wire_token(const char *, size_t);
cJSON *rf_media_wire_json(const RFResponse *, size_t cap);
RFMediaResult rf_media_wire_http(int delivered, long status);
RFMediaResult rf_media_wire_range(const RFMediaCopy *, uint64_t offset, size_t length,
    const RFNocMediaResponse *);
int rf_media_wire_control(const RFMediaIntent *, char body[4097]);
RFMediaResult rf_media_wire_send(const RFNoc *, const RFMediaIntent *, RFMediaReceipt *);
RFMediaResult rf_media_wire_catalog(const RFNoc *, RFMediaStore *, unsigned actions,
    RFNocMediaCancelled, void *, uint64_t *history_epoch);
#endif
