// @relation(RF-SWT-BUNK-E2E, scope=range_start, role=Test)
/* scripts/test-bunk-e2e.mjs owns the temporary profile, clock and NOC.
 * Each invocation reopens the real store. Never pass the PAT in argv. */
#include "noc_sync.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
  char pat[70];
  if (argc != 6 || strncmp(argv[1], "https://127.0.0.1:", 18) ||
      !fgets(pat, sizeof pat, stdin) || !getenv("TZ")) return 1;
  pat[strcspn(pat, "\n")] = 0;
  RFNoc noc = { argv[1], pat, argv[2], NULL };
  RFStore store = {0};
  RFCivil today = rf_date_parse(argv[4]);
  if (!today.year || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return 1;
  if (rf_store_open(&store, argv[3]) != SQLITE_OK) {
    curl_global_cleanup();
    return 1;
  }
  int pages = 0, result;
  do {
    result = rf_bunk_sync(&noc, &store, today, getenv("TZ"));
    ++pages;
  } while (result == 2 && !strcmp(argv[5], "complete") && pages < 100);
  printf("%d %d\n", result, pages);
  rf_store_close(&store);
  curl_global_cleanup();
  return 0;
}
// @relation(RF-SWT-BUNK-E2E, scope=range_end, role=Test)
