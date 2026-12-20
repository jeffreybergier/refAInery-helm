#ifndef RF_NOC_TRANSPORT_H
#define RF_NOC_TRANSPORT_H

#include <curl/curl.h>
#include <stddef.h>

typedef struct { const char *origin, *pat, *ca; } RFNoc;
typedef struct { long status; char *data; size_t length; } RFResponse;

int rf_noc_origin_valid(const char *origin);
/* Call curl_global_init before starting workers. Pass a zeroed response;
 * release it after every request, including failures. No redirects or proxies. */
int rf_noc_request(const RFNoc *noc, const char *path, const char *json,
                   RFResponse *response);
/* POST with an explicit X-Refainery-Request kind: read, reply, submit,
 * wrap-up, cancel, steer or mess-send. */
int rf_noc_request_kind(const RFNoc *noc, const char *path, const char *kind,
                        const char *json, RFResponse *response);
void rf_noc_response_free(RFResponse *response);
#endif
