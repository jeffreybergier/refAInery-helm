#include "worker.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct RFWorker {
  SDL_Thread *thread;
  SDL_mutex *mutex;
  SDL_cond *wake;
  char *path;
  int stop;
  RFPage *pending;
  RFPage *ready;
  RFRequest request;
};

static int seed(RFStore *store)
{
  char cursor[RF_CURSOR_SIZE];
  int rc = rf_store_cursor_get(store, RF_MESS, cursor);
  if (rc != SQLITE_OK || !strcmp(cursor, "preview-v1")) return rc;
  if (cursor[0]) return SQLITE_MISMATCH;
  rc = rf_store_begin(store);
  if (rc != SQLITE_OK) return rc;
  static const char *const titles[] = {
    "Boiler Room", "Night Shift", "Dispatch", "Machine Room", "Workshop · 工房"
  };
  static const char *const chat[] = {
    "Pressure is steady. I’ll keep an eye on the east valve.",
    "Copy that. Meet me at the platform when the bell rings.",
    "作業完了。次のシフトに引き継ぎます。 🔧",
    "The spare gauge turned up in the tool cupboard.",
    "Mark the older readings for review, but leave them in the log."
  };
  static const char *const floor[] = {
    "Inspecting the work queue and loading the saved context.",
    "Two checks passed. Writing the report before the next step.",
    "The tool returned a warning. Nothing has been deployed.",
    "Collected the run logs and verified the fixture.",
    "Waiting for the coordinator to dispatch the next task."
  };
  for (int module = RF_MESS; rc == SQLITE_OK && module <= RF_FLOOR; ++module) {
    for (int i = 0; rc == SQLITE_OK && i < 120; ++i) {
      char thread[24];
      char title[RF_TITLE_SIZE];
      (void)snprintf(thread, sizeof thread, "preview-%03d", i);
      if (i < 5 && module == RF_MESS)
        (void)snprintf(title, sizeof title, "%s", titles[i]);
      else
        (void)snprintf(title, sizeof title, "%s %03d",
                       module == RF_MESS ? "Dispatch line" : "Foundry run", i + 1);
      rc = rf_store_thread(store, (RFModule)module, thread, 2000 - i, title);
      int total = i == 0 ? 12000 : 12;
      for (int j = 0; rc == SQLITE_OK && j < total; ++j) {
        char event[24];
        (void)snprintf(event, sizeof event, "log-%05d", j);
        const char *author = module == RF_MESS ? (j % 2 ? "Ada" : "Sparks") :
          (j % 2 ? "Coordinator" : "Worker");
        rc = rf_store_entry(store, (RFModule)module, thread, event, j, author,
                            (module == RF_MESS ? chat : floor)[j % 5]);
      }
    }
  }
  if (rc == SQLITE_OK) rc = rf_store_cursor_set(store, RF_MESS, "preview-v1");
  if (rc == SQLITE_OK) rc = rf_store_commit(store);
  if (rc != SQLITE_OK) (void)rf_store_rollback(store);
  return rc;
}

static int compose(RFStore *store, const RFRequest *request)
{
  RFSend send = { .module = request->module, .created = (int64_t)time(NULL) };
  unsigned int nonce[4];
  sqlite3_randomness((int)sizeof nonce, nonce);
  (void)snprintf(send.operation, sizeof send.operation,
                 "preview-%08x%08x%08x%08x", nonce[0], nonce[1], nonce[2], nonce[3]);
  memcpy(send.thread, request->thread, sizeof send.thread);
  memcpy(send.text, request->text, sizeof send.text);
  return rf_store_send(store, &send);
}

static void process(RFStore *store, int start, const RFRequest *request,
                    RFPage *page)
{
  page->serial = request->serial;
  page->action = request->action;
  page->result = start;
  if (start != SQLITE_OK) return;
  const RFKey *before = request->older ? &request->before : NULL;
  if (request->action == RF_LOAD_LIST) {
    page->result = rf_store_threads(store, request->module, before,
                                    page->rows.threads, RF_WINDOW_PAGE, &page->count);
    return;
  }
  if (request->action == RF_COMPOSE) page->result = compose(store, request);
  if (page->result != SQLITE_OK) return;
  page->result = rf_store_entries(store, request->module, request->thread,
                                  before, page->rows.entries, RF_WINDOW_PAGE,
                                  &page->count);
  if (page->result == SQLITE_OK && !request->older)
    page->result = rf_store_outbox(store, request->module, request->thread,
                                   page->pending, RF_WINDOW_OUTBOX, &page->pending_count);
}

static int work(void *data)
{
  RFWorker *worker = data;
  RFStore store;
  int start = rf_store_open(&store, worker->path);
  if (start == SQLITE_OK) start = seed(&store);
  (void)SDL_LockMutex(worker->mutex);
  while (!worker->stop) {
    if (!worker->pending) {
      if (SDL_CondWait(worker->wake, worker->mutex) < 0) break;
      continue;
    }
    RFPage *page = worker->pending;
    RFRequest request = worker->request;
    worker->pending = NULL;
    (void)SDL_UnlockMutex(worker->mutex);
    process(&store, start, &request, page);
    (void)SDL_LockMutex(worker->mutex);
    free(worker->ready);
    worker->ready = page;
  }
  (void)SDL_UnlockMutex(worker->mutex);
  rf_store_close(&store);
  return 0;
}

RFWorker *rf_worker_start(const char *path)
{
  RFWorker *worker = calloc(1, sizeof *worker);
  if (!worker) return NULL;
  worker->mutex = SDL_CreateMutex();
  worker->wake = SDL_CreateCond();
  size_t size = strlen(path) + 1;
  worker->path = malloc(size);
  if (worker->mutex && worker->wake && worker->path) {
    memcpy(worker->path, path, size);
    worker->thread = SDL_CreateThread(work, "client-store", worker);
  }
  if (worker->thread) return worker;
  rf_worker_stop(worker);
  return NULL;
}

int rf_worker_submit(RFWorker *worker, const RFRequest *request)
{
  RFPage *page = calloc(1, sizeof *page);
  if (!page) return 0;
  (void)SDL_LockMutex(worker->mutex);
  int accepted = !worker->stop && !worker->pending;
  if (accepted) {
    worker->request = *request;
    worker->pending = page;
    (void)SDL_CondSignal(worker->wake);
  }
  (void)SDL_UnlockMutex(worker->mutex);
  if (!accepted) free(page);
  return accepted;
}

RFPage *rf_worker_take(RFWorker *worker)
{
  (void)SDL_LockMutex(worker->mutex);
  RFPage *page = worker->ready;
  worker->ready = NULL;
  (void)SDL_UnlockMutex(worker->mutex);
  return page;
}

void rf_worker_stop(RFWorker *worker)
{
  if (!worker) return;
  if (worker->thread) {
    (void)SDL_LockMutex(worker->mutex);
    worker->stop = 1;
    (void)SDL_CondSignal(worker->wake);
    (void)SDL_UnlockMutex(worker->mutex);
    SDL_WaitThread(worker->thread, NULL);
  }
  if (worker->wake) SDL_DestroyCond(worker->wake);
  if (worker->mutex) SDL_DestroyMutex(worker->mutex);
  free(worker->ready);
  free(worker->pending);
  free(worker->path);
  free(worker);
}
