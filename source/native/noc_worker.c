#include "noc_worker.h"
#include "noc_outbox.h"

#include <SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/crypto.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct RFNocWorker {
  char origin[280], pat[69], ca[2048], db[2048], selected[RF_ID_SIZE];
  SDL_mutex *lock;
  SDL_Thread *thread;
  SDL_atomic_t stop, revision;
  RFModule module;
  int fixture;
  /* Single in-flight action slot; the UI enqueues and the worker executes. */
  char a_kind[16], a_path[512], a_body[2048], outcome[96];
  int a_pending, a_running;
};

static int append(char *out, size_t size, const char *prefix, const char *name)
{
  int n = snprintf(out, size, "%s%s", prefix, name);
  return n > 0 && (size_t)n < size;
}

static int line(FILE *file, char *out, size_t cap)
{
  char buffer[300];
  if (!fgets(buffer, sizeof buffer, file)) return 0;
  size_t n = strcspn(buffer, "\r\n");
  int ok = n > 0 && n < cap && buffer[n] == '\n';
  if (ok) { memcpy(out, buffer, n); out[n] = 0; }
  OPENSSL_cleanse(buffer, sizeof buffer);
  return ok;
}

int rf_noc_worker_config(RFNocWorker **out, const char *prefs, char *db, size_t size)
{
  char profile[2048];
  if (!append(profile, sizeof profile, prefs, "noc.profile")) return -1;
  int fd = open(profile, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return errno == ENOENT ? 0 : -1;
  struct stat attributes;
  if (fstat(fd, &attributes) || !S_ISREG(attributes.st_mode) ||
      attributes.st_uid != getuid() || (attributes.st_mode & 077) || attributes.st_size > 400) {
    close(fd); return -1;
  }
  FILE *file = fdopen(fd, "r");
  if (!file) { close(fd); return -1; }
  RFNocWorker *w = calloc(1, sizeof *w);
  int ok = w && line(file, w->origin, sizeof w->origin) &&
    line(file, w->pat, sizeof w->pat) && fgetc(file) == EOF &&
    rf_noc_origin_valid(w->origin) && strlen(w->pat) == 68 &&
    !strncmp(w->pat, "rfn_", 4) && strspn(w->pat + 4, "0123456789abcdef") == 64;
  fclose(file);
  if (ok) {
    char auth_scope[sizeof w->origin + sizeof w->pat + 1], name[80];
    unsigned char digest[SHA256_DIGEST_LENGTH];
    snprintf(auth_scope, sizeof auth_scope, "%s|%s", w->origin, w->pat);
    SHA256((const unsigned char *)auth_scope, strlen(auth_scope), digest);
    OPENSSL_cleanse(auth_scope, sizeof auth_scope);
    for (size_t i = 0; i < sizeof digest; ++i) snprintf(name + 2 * i, 3, "%02x", digest[i]);
    memcpy(name + 2 * sizeof digest, ".sqlite", 8);
    char *base = SDL_GetBasePath();
    ok = append(w->db, sizeof w->db, prefs, name) && append(db, size, w->db, "") &&
         base && append(w->ca, sizeof w->ca, base, "cacert.pem");
    SDL_free(base);
    char ca[2048];
    if (ok && !strncmp(w->origin, "https://127.0.0.1:", 18) &&
        append(ca, sizeof ca, prefs, "fixture-ca.pem") && !access(ca, R_OK)) {
      ok = append(w->ca, sizeof w->ca, ca, "");
      w->fixture = ok;
    }
  }
  if (ok) { w->lock = SDL_CreateMutex(); ok = w->lock != NULL; }
  if (!ok) {
    if (w) { OPENSSL_cleanse(w, sizeof *w); free(w); }
    return -1;
  }
  *out = w;
  return 1;
}

static int work(void *opaque)
{
  RFNocWorker *w = opaque;
  RFStore db;
  if (rf_store_open(&db, w->db) != SQLITE_OK) return 1;
  RFNoc noc = { w->origin, w->pat, w->ca };
  while (!SDL_AtomicGet(&w->stop)) {
    int before = sqlite3_total_changes(db.db);
    if (w->fixture) (void)rf_noc_dispatch(&noc, &db);
    if (!SDL_AtomicGet(&w->stop)) (void)rf_noc_floor(&noc, &db);
    if (!SDL_AtomicGet(&w->stop)) (void)rf_noc_mess(&noc, &db);
    if (before != sqlite3_total_changes(db.db)) SDL_AtomicIncRef(&w->revision);
    SDL_LockMutex(w->lock);
    RFModule module = w->module;
    char selected[RF_ID_SIZE];
    memcpy(selected, w->selected, sizeof selected);
    SDL_UnlockMutex(w->lock);
    before = sqlite3_total_changes(db.db);
    if (!SDL_AtomicGet(&w->stop) && *selected) (void)rf_noc_history(&noc, &db, module, selected);
    if (before != sqlite3_total_changes(db.db)) SDL_AtomicIncRef(&w->revision);
    char kind[16], path[512], body[2048];
    SDL_LockMutex(w->lock);
    int pending = w->a_pending;
    if (pending) {
      memcpy(kind, w->a_kind, sizeof kind);
      memcpy(path, w->a_path, sizeof path);
      memcpy(body, w->a_body, sizeof body);
      w->a_pending = 0;
      w->a_running = 1;
    }
    SDL_UnlockMutex(w->lock);
    if (pending) {
      char result[96];
      if (!strcmp(kind, "statistics")) {
        int ok = rf_noc_statistics(&noc, &db, path);
        (void)snprintf(result, sizeof result, "%s",
                       ok ? "STATISTICS UPDATED" : "STATISTICS FAILED");
      } else {
        static const char *const names[] = {
          "ACTION FAILED", "ACTION ACCEPTED", "ACTION OUTCOME UNKNOWN",
          "ACTION REJECTED"
        };
        int outcome = rf_noc_action(&noc, kind, path, body[0] ? body : NULL);
        (void)snprintf(result, sizeof result, "%s",
                       (unsigned)outcome < sizeof names / sizeof names[0]
                         ? names[outcome] : "ACTION FAILED");
      }
      SDL_LockMutex(w->lock);
      (void)snprintf(w->outcome, sizeof w->outcome, "%s", result);
      w->a_running = 0;
      SDL_UnlockMutex(w->lock);
    }
    for (int i = 0; i < 20 && !SDL_AtomicGet(&w->stop); ++i) {
      SDL_Delay(100);
      SDL_LockMutex(w->lock);
      int changed = module != w->module || strcmp(selected, w->selected);
      SDL_UnlockMutex(w->lock);
      if (changed) break;
    }
  }
  rf_store_close(&db);
  return 0;
}

int rf_noc_worker_start(RFNocWorker *w)
{
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return 0;
  w->thread = SDL_CreateThread(work, "NOC sync", w);
  if (!w->thread) curl_global_cleanup();
  return w->thread != NULL;
}

int rf_noc_worker_writable(const RFNocWorker *w) { return w && w->fixture; }

int rf_noc_worker_action(RFNocWorker *w, const char *kind, const char *path,
                         const char *json)
{
  if (!w || !kind || !path || strlen(kind) >= sizeof w->a_kind ||
      strlen(path) >= sizeof w->a_path) return 0;
  int ok = 0;
  SDL_LockMutex(w->lock);
  if (!w->a_pending && !w->a_running) {
    (void)snprintf(w->a_kind, sizeof w->a_kind, "%s", kind);
    (void)snprintf(w->a_path, sizeof w->a_path, "%s", path);
    (void)snprintf(w->a_body, sizeof w->a_body, "%s", json ? json : "");
    w->a_pending = 1;
    ok = 1;
  }
  SDL_UnlockMutex(w->lock);
  return ok;
}

int rf_noc_worker_busy(const RFNocWorker *w)
{
  if (!w) return 0;
  int busy;
  SDL_LockMutex(w->lock);
  busy = w->a_pending || w->a_running;
  SDL_UnlockMutex(w->lock);
  return busy;
}

int rf_noc_worker_outcome(RFNocWorker *w, char *out, size_t size)
{
  if (!w) return 0;
  int has = 0;
  SDL_LockMutex(w->lock);
  if (w->outcome[0]) {
    (void)snprintf(out, size, "%s", w->outcome);
    w->outcome[0] = '\0';
    has = 1;
  }
  SDL_UnlockMutex(w->lock);
  return has;
}

void rf_noc_worker_select(RFNocWorker *w, RFModule module, const char *thread)
{
  if (!w) return;
  SDL_LockMutex(w->lock);
  w->module = module;
  snprintf(w->selected, sizeof w->selected, "%s", thread);
  SDL_UnlockMutex(w->lock);
}

unsigned rf_noc_worker_revision(RFNocWorker *w)
{
  return w ? (unsigned)SDL_AtomicGet(&w->revision) : 0;
}

void rf_noc_worker_close(RFNocWorker *w)
{
  if (!w) return;
  if (w->thread) {
    SDL_AtomicSet(&w->stop, 1);
    SDL_WaitThread(w->thread, NULL);
    curl_global_cleanup();
  }
  SDL_DestroyMutex(w->lock);
  OPENSSL_cleanse(w, sizeof *w);
  free(w);
}
