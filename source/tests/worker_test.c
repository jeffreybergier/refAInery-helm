#include "worker.h"

#include <SDL.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RFPage *request(RFWorker *worker, const RFRequest *input)
{
  assert(rf_worker_submit(worker, input));
  for (int i = 0; i < 500; ++i) {
    RFPage *page = rf_worker_take(worker);
    if (page) {
      assert(page->serial == input->serial && page->result == SQLITE_OK);
      return page;
    }
    SDL_Delay(10);
  }
  abort();
}

int main(void)
{
  assert(SDL_Init(SDL_INIT_TIMER) == 0);
  RFWorker *worker = rf_worker_start(":memory:");
  assert(worker);
  RFRequest input = { .action = RF_LOAD_LIST, .module = RF_MESS, .serial = 1 };
  RFPage *page = request(worker, &input);
  assert(page->count == RF_WINDOW_PAGE);
  (void)snprintf(input.thread, sizeof input.thread, "%s", page->rows.threads[0].id);
  free(page);
  input.action = RF_LOAD_DETAIL;
  ++input.serial;
  page = request(worker, &input);
  assert(page->count == RF_WINDOW_PAGE && page->pending_count == 0);
  input.before = page->rows.entries[page->count - 1].key;
  free(page);
  input.older = 1;
  ++input.serial;
  page = request(worker, &input);
  assert(page->count == RF_WINDOW_PAGE);
  assert(page->rows.entries[0].key.time < input.before.time);
  free(page);
  input.older = 0;
  input.action = RF_COMPOSE;
  ++input.serial;
  (void)snprintf(input.text, sizeof input.text, "Hold the line 🔧");
  page = request(worker, &input);
  assert(page->pending_count == 1 && page->pending[0].status == RF_QUEUED);
  assert(strcmp(page->pending[0].text, input.text) == 0);
  free(page);
  rf_worker_stop(worker);
  SDL_Quit();
  puts("worker: seeded projection, background loads and committed compose passed");
  return 0;
}
