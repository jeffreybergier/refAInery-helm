#include "noc_transport.h"
#include <assert.h>
#include <curl/curl.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
  if (argc == 1) {
    assert(!rf_noc_origin_valid("http://127.0.0.1:8000"));
    assert(!rf_noc_origin_valid("https://localhost:8000"));
    assert(!rf_noc_origin_valid("https://user@noc.example"));
    assert(!rf_noc_origin_valid("https://noc.example/path"));
    assert(!rf_noc_origin_valid("https://noc.example?pat=bad"));
    assert(!rf_noc_origin_valid("https://noc.example:65536"));
    assert(rf_noc_origin_valid("https://noc.example"));
    assert(rf_noc_origin_valid("https://127.0.0.1:18443"));
    return 0;
  }
  if (argc != 3) return 2;
  char pat[128];
  if (!fgets(pat, sizeof pat, stdin)) return 2;
  pat[strcspn(pat, "\r\n")] = '\0';
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return 2;
  RFNoc noc = { argv[1], pat, argv[2], rf_noc_reads_create() };
  RFResponse response = {0};
  int ok = rf_noc_request(&noc, "/api/status", NULL, &response);
  printf("transport=%d status=%ld\n", ok, response.status);
  ok = ok && response.status == 200 && response.length > 2 && response.data[0] == '{';
  rf_noc_response_free(&response);
  if (ok) {
    ok = rf_noc_request(&noc, "/api/status", NULL, &response) && response.status == 200;
    rf_noc_response_free(&response);
  }
  rf_noc_reads_destroy(noc.reads);
  curl_global_cleanup();
  return ok ? 0 : 1;
}
