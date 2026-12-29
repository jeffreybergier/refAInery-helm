#ifndef RF_IOS_MEDIA_SAMPLE_H
#define RF_IOS_MEDIA_SAMPLE_H

#include <math.h>
#include <stdint.h>

// @relation(RF-SW-MEDIA-HELM-016, scope=range_start, role=Implementation)
static inline int64_t rf_ios_media_ms(double seconds)
{
  double ms = round(seconds * 1000.0);
  return isfinite(ms) && seconds >= 0 && ms < 0x1p63 ? (int64_t)ms : -1;
}

static inline int rf_ios_media_seek_reached(int64_t actual, int64_t target)
{
  return actual >= 0 && target >= 0 &&
    (actual >= target ? actual - target : target - actual) <= 1;
}
// @relation(RF-SW-MEDIA-HELM-016, scope=range_end)

typedef enum {
  RF_IOS_MEDIA_PROBE_IDLE,
  RF_IOS_MEDIA_PROBE_AFTER_UI,
  RF_IOS_MEDIA_PROBE_ARMED
} RFIOSMediaProbe;

/* Claim a one-shot only at the matching boundary. AFTER_UI isn't a
 * run-loop callback yet, so UIKit pumping cannot consume it. */
static inline int rf_ios_media_take_probe(RFIOSMediaProbe *probe, RFIOSMediaProbe expected)
{
  if (*probe != expected) return 0;
  *probe = RF_IOS_MEDIA_PROBE_IDLE;
  return 1;
}

/* A start request benefits from a short chance to advance. Return -1
 * when the regular watchdog is already due at or before the probe. */
static inline double rf_ios_media_probe_delay(double watchdog_in, int needs_progress)
{
  double delay = needs_progress ? 0.025 : 0.;
  return delay < watchdog_in ? delay : -1.;
}

// @relation(RF-SW-MEDIA-HELM-027, scope=line, role=Implementation)
static inline int rf_ios_media_has_started(int64_t anchor, int64_t actual, double rate)
{
  return anchor >= 0 && actual > anchor && rate > 0;
}

// @relation(RF-SW-HELM-POD-003, scope=line, role=Implementation)
static inline int rf_ios_podcast_advanced(int64_t anchor, int64_t actual)
{
  return anchor >= 0 && actual > anchor;
}

#endif
