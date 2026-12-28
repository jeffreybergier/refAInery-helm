#include "media_sample.h"
#include <assert.h>
#include <math.h>

int main(void)
{
  // @relation(RF-SWT-MEDIA-HELM-016, scope=range_start, role=Test)
  assert(rf_ios_media_ms(NAN) == -1);
  assert(rf_ios_media_ms(INFINITY) == -1);
  assert(rf_ios_media_ms(-0.01) == -1);
  assert(rf_ios_media_ms(0) == 0);
  assert(rf_ios_media_ms(1.2347) == 1235);
  assert(rf_ios_media_ms(0x1p63 / 1000) == -1);
  assert(!rf_ios_media_seek_reached(-1, 0));
  assert(!rf_ios_media_seek_reached(1000, 2000));
  assert(rf_ios_media_seek_reached(2000, 2000));
  assert(rf_ios_media_seek_reached(2001, 2000)); /* native timebase quantization */
  assert(!rf_ios_media_seek_reached(2002, 2000));
  assert(!rf_ios_media_seek_reached(INT64_MAX, 0));
  assert(!rf_ios_media_seek_reached(0, INT64_MAX));
  // @relation(RF-SWT-MEDIA-HELM-016, scope=range_end)

  // @relation(RF-SWT-MEDIA-HELM-027, scope=range_start, role=Test)
  assert(!rf_ios_media_has_started(0, 0, 1));
  assert(!rf_ios_media_has_started(0, 100, 0));
  assert(!rf_ios_media_has_started(-1, 100, 1));
  assert(rf_ios_media_has_started(100, 101, 1));
  // @relation(RF-SWT-MEDIA-HELM-027, scope=range_end)
  return 0;
}
