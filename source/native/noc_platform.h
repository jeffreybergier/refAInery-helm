#ifndef RF_NOC_PLATFORM_H
#define RF_NOC_PLATFORM_H

#include <stddef.h>

/* Platform configuration only. The SDL client and worker own NOC workflows. */
typedef struct {
  char origin[280], pat[69], ca[2048], db[2048];
  int fixture, mess_text;
} RFNocProfile;

/* 1 connected, 0 standalone, -1 invalid configuration. */
int rf_noc_profile_load(RFNocProfile *profile, const char *prefs);
void rf_noc_profile_clear(RFNocProfile *profile);
int rf_noc_platform_init(void);
void rf_noc_platform_shutdown(void);
#endif
