#include "noc_worker.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The worker artwork fetch path must keep the event id when the &part=
 * suffix is appended: a stale cursor once overwrote the encoded event and
 * every emoji fetch came back 400 from NOC. */
int main(void)
{
  char path[1600];

  assert(rf_media_request_path(path, sizeof path, "!helm:fixture.test",
                               "$helm-multi", 1) > 0);
  assert(!strcmp(path, "/api/mess/media?id=%21helm%3Afixture.test"
                          "&event=%24helm-multi&part=1"));

  /* A standalone attachment (part < 0) carries no part index. */
  assert(rf_media_request_path(path, sizeof path, "!helm:fixture.test",
                               "$helm-denied", -1) > 0);
  assert(!strcmp(path, "/api/mess/media?id=%21helm%3Afixture.test"
                          "&event=%24helm-denied"));

  /* Part 0 is a valid index and must survive the append. */
  assert(rf_media_request_path(path, sizeof path, "t", "$e", 0) > 0);
  assert(!strcmp(path, "/api/mess/media?id=t&event=%24e&part=0"));

  /* Reserved characters in the event are percent-encoded, not passed raw. */
  assert(rf_media_request_path(path, sizeof path, "t", "$a b/c", 3) > 0);
  assert(!strcmp(path, "/api/mess/media?id=t&event=%24a%20b%2Fc&part=3"));

  /* Truncated output reports failure and stays NUL-terminated. */
  assert(rf_media_request_path(path, 12, "!helm:fixture.test", "$helm-multi",
                               1) == 0);
  assert(strlen(path) <= 11);
  assert(rf_media_request_path(path, 40, "!helm:fixture.test", "$helm-multi",
                               1) == 0);
  assert(strlen(path) <= 39);

  puts("noc-worker-test ok");
  return 0;
}