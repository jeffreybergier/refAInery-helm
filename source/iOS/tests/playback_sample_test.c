#include "media_sample.h"
#include "media_audio_lifetime.h"
#include "media_mp3.h"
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

static void legacy_cbr_info(void)
{
  /* MPEG-2 mono, 16 kHz: 180-byte Info frame (40 kb/s), then two
   * 144-byte audio frames (32 kb/s). The original representation is intact. */
  unsigned char bytes[45 + 180 + 2 * 144] = {
    [0] = 'I', 'D', '3', 4, [9] = 35,
    [45] = 0xff, 0xf3, 0x58, 0xc4,
    [58] = 'I', 'n', 'f', 'o', [65] = 3, [69] = 2, [72] = 1, [73] = 212,
    [225] = 0xff, 0xf3, 0x48, 0xc4,
    [369] = 0xff, 0xf3, 0x48, 0xc4,
  };
  assert(rf_ios_mp3_legacy_offset(bytes, sizeof bytes) == 225);
  assert(rf_ios_mp3_legacy_offset(bytes, sizeof bytes - 1) == 0); /* incomplete */
  bytes[58] = 'X';
  assert(rf_ios_mp3_legacy_offset(bytes, sizeof bytes) == 0); /* no CBR Info tag */
  bytes[58] = 'I';
  bytes[47] = 0x48;
  assert(rf_ios_mp3_legacy_offset(bytes, sizeof bytes) == 0); /* leave ordinary MP3 alone */
  bytes[47] = 0x58;
  bytes[371] = 0x58;
  assert(rf_ios_mp3_legacy_offset(bytes, sizeof bytes) == 0); /* variable audio bitrate */
  bytes[371] = 0x48;
  for (size_t i = 0; i < sizeof bytes; ++i)
    assert(rf_ios_mp3_legacy_offset(bytes, i) == 0);
}

static void prompt_probes_keep_the_existing_watchdog(void)
{
  /* A resolved local item or a command without a playhead requirement can
   * sample on the next run-loop turn, rather than a full timer period later. */
  assert(rf_ios_media_probe_delay(.1, 0) == 0.);
  /* A one-shot start probe gives the decoder time to advance. Don't
   * schedule it at or after the unchanged regular watchdog deadline. */
  assert(rf_ios_media_probe_delay(.1, 1) == .025);
  assert(rf_ios_media_probe_delay(.025, 1) < 0.);
  assert(rf_ios_media_probe_delay(.01, 1) < 0.);
  assert(rf_ios_media_probe_delay(0., 0) < 0.);
  assert(rf_ios_media_probe_delay(-.01, 0) < 0.);
}

static void deferred_probe_is_claimed_once_after_the_ui_turn(void)
{
  RFIOSMediaProbe probe = RF_IOS_MEDIA_PROBE_AFTER_UI;
  assert(!rf_ios_media_take_probe(&probe, RF_IOS_MEDIA_PROBE_ARMED));
  assert(rf_ios_media_take_probe(&probe, RF_IOS_MEDIA_PROBE_AFTER_UI));
  assert(!rf_ios_media_take_probe(&probe, RF_IOS_MEDIA_PROBE_AFTER_UI));
}

static void ui_yield_does_not_rearm_a_scheduled_or_cancelled_probe(void)
{
  RFIOSMediaProbe probe = RF_IOS_MEDIA_PROBE_ARMED;
  assert(!rf_ios_media_take_probe(&probe, RF_IOS_MEDIA_PROBE_AFTER_UI));
  assert(rf_ios_media_take_probe(&probe, RF_IOS_MEDIA_PROBE_ARMED));
  assert(!rf_ios_media_take_probe(&probe, RF_IOS_MEDIA_PROBE_AFTER_UI));
}

int main(void)
{
  audio_lifetime();
  prompt_probes_keep_the_existing_watchdog();
  deferred_probe_is_claimed_once_after_the_ui_turn();
  ui_yield_does_not_rearm_a_scheduled_or_cancelled_probe();
  legacy_cbr_info();
  // @relation(RF-SWT-HELM-POD-001, scope=range_start, role=Test)
  assert(!rf_ios_podcast_advanced(500, 500)); /* seek directly to EOF */
  assert(!rf_ios_podcast_advanced(-1, 500));  /* unknown playback anchor */
  assert(!rf_ios_podcast_advanced(500, 499)); /* backward or invalid sample */
  assert(rf_ios_podcast_advanced(499, 500));  /* no duration threshold */
  // @relation(RF-SWT-HELM-POD-001, scope=range_end)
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
