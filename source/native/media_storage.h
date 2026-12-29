#ifndef RF_MEDIA_STORAGE_H
#define RF_MEDIA_STORAGE_H

#include "media_adapter.h"

/* A successful background lookup pins an exact complete file or memory copy.
 * Exactly one of path/memory is set; memory has copy.bytes bytes.
 * Release on either thread; filesystem cleanup runs off the caller thread. */
typedef struct {
  const char *path;
  void *token;
  const unsigned char *memory;
} RFMediaLease;
RFMediaResult rf_media_lease_acquire(const char *, const RFMediaCopy *, RFMediaLease *);
void rf_media_lease_release(RFMediaLease *);

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include "media_platform.h"
RFMediaResult rf_ios_native_lease_acquire(const char *, const RFMediaCopy *, RFIOSMediaLease *);
void rf_ios_native_lease_release(RFIOSMediaLease *);
#endif
#endif
#endif
