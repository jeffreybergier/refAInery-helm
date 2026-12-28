#include "media_sample.h"
#include "media_audio_lifetime.h"
#include <assert.h>
#include <math.h>

static void deactivate(void *context)
{
  ++*(int *)context;
}

// @relation(RF-SWT-MEDIA-HELM-022, RF-SWT-MEDIA-HELM-023, RF-SWT-MEDIA-HELM-024, scope=range_start, role=Test)
static void audio_lifetime(void)
{
  RFIOSMediaAudioLifetime audio={0};
  int releases=0;
  /* Play activated audio, then EOF unloads it. A synchronous replacement is
   * already resolving its lease by the queued idle-cleanup turn. */
  rf_ios_media_audio_acquired(&audio);
  rf_ios_media_audio_cleanup(&audio,1,deactivate,&releases);
  assert(releases==0);
  /* A second cleanup with the replacement still present changes nothing. */
  rf_ios_media_audio_cleanup(&audio,1,deactivate,&releases);
  assert(releases==0);
  /* Stop, final EOF or failure of the replacement: no current load. */
  rf_ios_media_audio_cleanup(&audio,0,deactivate,&releases);
  assert(releases==1);
  rf_ios_media_audio_cleanup(&audio,0,deactivate,&releases);
  assert(releases==1);
  rf_ios_media_audio_acquired(&audio);
  rf_ios_media_audio_cleanup(&audio,0,deactivate,&releases);
  assert(releases==2);
}
// @relation(RF-SWT-MEDIA-HELM-022, RF-SWT-MEDIA-HELM-023, RF-SWT-MEDIA-HELM-024, scope=range_end)

int main(void)
{
  audio_lifetime();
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
