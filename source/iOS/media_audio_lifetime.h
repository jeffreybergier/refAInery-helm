#ifndef RF_IOS_MEDIA_AUDIO_LIFETIME_H
#define RF_IOS_MEDIA_AUDIO_LIFETIME_H

// @relation(RF-SW-MEDIA-HELM-022, RF-SW-MEDIA-HELM-023, RF-SW-MEDIA-HELM-024, scope=range_start, role=Implementation)
/* Main-thread state owned by the bridge, not by the current AVPlayerItem. */
typedef struct { int active; } RFIOSMediaAudioLifetime;

static inline void rf_ios_media_audio_acquired(RFIOSMediaAudioLifetime *audio)
{
  audio->active=1;
}

/* Check after the synchronous unload/load handoff has returned, or on close.
 * Even a replacement still resolving its lease owns the audio session. */
static inline void rf_ios_media_audio_cleanup(RFIOSMediaAudioLifetime *audio,int has_load,
    void (*deactivate)(void *),void *context)
{
  if (!audio->active || has_load) return;
  audio->active=0;
  deactivate(context);
}
// @relation(RF-SW-MEDIA-HELM-022, RF-SW-MEDIA-HELM-023, RF-SW-MEDIA-HELM-024, scope=range_end)
#endif
