#ifndef RF_NOC_TRANSPORT_H
#define RF_NOC_TRANSPORT_H
#include "mail_limits.h"

#include <stddef.h>
#include <string.h>

static inline const char *rf_noc_intent(const char *path)
{
  return !strcmp(path, "/api/mess/send-image") ? "mess-send-image" :
         !strcmp(path, "/api/mess/send") ? "mess-send" :
         !strcmp(path, "/api/requests") ? "submit" : "reply";
}

/* Optional connection pool owned by one worker and immutable profile.
 * Never used for mutations, event streams or concurrent media transfers. */
typedef struct { const char *origin, *pat, *ca; void *reads; } RFNoc;
void *rf_noc_reads_create(void);
void rf_noc_reads_destroy(void *reads);
typedef struct { long status; char *data; size_t length; } RFResponse;

/* Borrowed until unregister on this thread. */
typedef struct { void (*lost)(void *); void *context; } RFNocAuthWatch;
int rf_noc_watch_auth(RFNocAuthWatch *watch);
int rf_noc_origin_valid(const char *origin);
/* Pass a zeroed response; release it after every request, including failures.
 * Invoke only from the transport worker. No redirects. */
int rf_noc_request(const RFNoc *noc, const char *path, const char *json,
                   RFResponse *response);
/* POST with an explicit X-RefAInery-Request kind: read, reply, submit,
 * wrap-up, cancel, steer, mess-send or rec-control. */
int rf_noc_request_kind(const RFNoc *noc, const char *path, const char *kind,
                        const char *json, RFResponse *response);
void rf_noc_response_free(RFResponse *response);

typedef struct {
  long status;
  size_t length;
  char content_range[96], etag[132], content_type[128], content_length[32];
} RFNocMediaResponse;
typedef int (*RFNocMediaCancelled)(void *);
/* Worker only. Publishes body and response only on complete HTTP delivery. */
int rf_noc_media_get(const RFNoc *, const char *path, const char *range,
    const char *if_range, unsigned char *body, size_t cap,
    RFNocMediaResponse *, RFNocMediaCancelled, void *);
#endif
