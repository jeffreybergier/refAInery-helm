#ifndef RF_NOC_PLATFORM_H
#define RF_NOC_PLATFORM_H

#include <stddef.h>
#include "noc_transport.h"

/* Platform configuration only. The SDL client and worker own NOC workflows. */
typedef struct {
  char origin[280], pat[69], ca[2048], db[2048];
  RFNocAuthWatch session_watch; /* Borrowed; sibling transport drains before NOC closes. */
  int bunk_session; /* Explicit web grant; native profiles use their PAT. */
} RFNocProfile;

/* Native credential entry. Check from a background thread only. */
int rf_noc_profile_set(RFNocProfile *profile, const char *origin, const char *pat);
long rf_noc_profile_check(const RFNocProfile *profile, const char *ca);
#ifdef RF_IOS_ACCOUNT
int rf_ios_credentials(RFNocProfile *profile);
#endif

/* 1 connected, 0 standalone, -1 invalid configuration. */
int rf_noc_profile_load(RFNocProfile *profile, const char *prefs);
void rf_noc_profile_clear(RFNocProfile *profile);
int rf_noc_display_zone(char zone[128]);
int rf_noc_platform_init(void);
void rf_noc_platform_shutdown(void);
#endif
