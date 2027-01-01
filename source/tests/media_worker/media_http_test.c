#include "noc_transport.h"
#include <assert.h>
#include <curl/curl.h>
#include <string.h>

static int cancelled(void *context) { return *(int *)context; }

// @relation(RF-SWT-MEDIA-HELM-010, scope=range_start, role=Test)
int main(int argc, char **argv)
{
  assert(argc == 3);
  assert(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
  RFNoc noc = {argv[1], "rfn_0000000000000000000000000000000000000000000000000000000000000000", argv[2], NULL};
  RFNocMediaResponse result = {0};
  unsigned char body[4] = {0};
  assert(rf_noc_media_get(&noc, "/api/file", "bytes=2-4", "\"rv_test\"", body, 3, &result, NULL, NULL));
  assert(result.status == 206 && result.length == 3 && !memcmp(body,"abc",3));
  assert(!strcmp(result.content_range,"bytes 2-4/8") && !strcmp(result.etag,"\"rv_test\"") &&
         !strcmp(result.content_type,"video/mp4") && !strcmp(result.content_length,"3"));
  const char *bad[] = {"/api/conflict", "/api/oversize", "/api/long-header", "/api/short", "/api/encoded"};
  for (size_t n=0;n<sizeof bad/sizeof *bad;++n) {
    result = (RFNocMediaResponse){0};
    assert(!rf_noc_media_get(&noc, bad[n], NULL, NULL, body, 3, &result, NULL, NULL));
    assert(!result.status && !memcmp(body,"abc",3));
  }
  assert(rf_noc_media_get(&noc, "/api/redirect", NULL, NULL, body, 3, &result, NULL, NULL));
  assert(result.status == 302);
  assert(!rf_noc_media_get(&noc, "/api/../other", NULL, NULL, body, 3, &result, NULL, NULL));
  assert(!rf_noc_media_get(&noc, "/api/%2e%2e/other", NULL, NULL, body, 3, &result, NULL, NULL));
  int stop=1;
  assert(!rf_noc_media_get(&noc, "/api/file", NULL, NULL, body, 3, &result, cancelled, &stop));
  RFResponse control={0};
  assert(!rf_noc_request(&noc, "/api/rec/control", "{}", &control));
  assert(rf_noc_request_kind(&noc, "/api/rec/control", "rec-control", "{}", &control));
  assert(control.status==200 && !strcmp(control.data,"{}"));
  rf_noc_response_free(&control);
  RFResponse sync={0};
  assert(rf_noc_request(&noc,"/api/sync?once=1",NULL,&sync));
  assert(sync.status==200 && sync.data && strstr(sync.data,"event: snapshot\n") && strstr(sync.data,"event: ready\n"));
  rf_noc_response_free(&sync);
  curl_global_cleanup();
}
// @relation(RF-SWT-MEDIA-HELM-010, scope=range_end)
