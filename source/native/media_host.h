#ifndef RF_MEDIA_HOST_H
#define RF_MEDIA_HOST_H

#include "media_adapter.h"

/* Linux host fixture adapter, not a decoder or a platform parity target.
 * Mount before opening; unmount with NULL after closing. On the UI owner,
 * pump once per fixture turn (even while hidden). Time is fixture-supplied. */
RFMediaResult rf_media_host_mount(const char *profile_namespace);
void rf_media_host_pump(uint64_t elapsed_ms);

#endif
