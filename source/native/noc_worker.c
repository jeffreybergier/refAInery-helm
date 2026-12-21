#include "noc_worker.h"
#include "noc_outbox.h"
#include "noc_media.h"
#include "noc_transport.h"
#include "parts.h"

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
  /* Bounded artwork rings: UI enqueues visible-window keys, the worker
   * fetches and decodes, the render loop reaps ready RGBA buffers. */
  struct { char thread[RF_ID_SIZE]; char event[512]; int part; } m_req[16];
  struct {
    char thread[RF_ID_SIZE]; char event[512]; int part;
    unsigned char *rgba; int w, h;
  } m_ready[4];
  int m_req_n, m_ready_n;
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

static void url_encode(char *out, size_t cap, const char *in)
{
  size_t o = 0;
  for (const char *p = in; *p && o + 3 < cap; ++p) {
    unsigned char c = (unsigned char)*p;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
      out[o++] = (char)c;
    else
      o += (size_t)snprintf(out + o, cap - o, "%%%02X", c);
  }
  out[o] = 0;
}

/* Assemble the worker's LINE pack preview fetch path. The event carries
 * "pack:<pack>/<asset>" (parts.h) and the fetch targets the NOC pack-media
 * route, which serves the asset's raw image bytes; the part index is
 * irrelevant here. The pack id is not NUL-terminated inside the event, so it
 * is copied into a bounded buffer (store pack ids fit RF_PACK_ID_SIZE).
 * Malformed events and oversized pack ids fail like truncation. */
static size_t rf_pack_media_path(char *out, size_t cap, const char *thread,
                                 const char *event)
{
  size_t plen;
  const char *asset;
  if (rf_pack_media_event_parse(event, &plen, &asset)) return 0;
  if (!plen || plen >= RF_PACK_ID_SIZE) return 0;
  char pack[RF_PACK_ID_SIZE];
  memcpy(pack, event + sizeof RF_PACK_MEDIA_PREFIX - 1, plen);
  pack[plen] = 0;
  size_t n = (size_t)snprintf(out, cap, "/api/mess/line-packs/media?id=");
  if (n >= cap) return 0;
  url_encode(out + n, cap - n, thread);
  n = strlen(out);
  n += (size_t)snprintf(out + n, cap - n, "&pack=");
  if (n >= cap) return 0;
  url_encode(out + n, cap - n, pack);
  n = strlen(out);
  n += (size_t)snprintf(out + n, cap - n, "&asset=");
  if (n >= cap) return 0;
  url_encode(out + n, cap - n, asset);
  return strlen(out);
}

/* Assemble the worker's artwork fetch path. Each encoded segment must
 * advance the cursor: appending &part= at a stale offset after the event
 * would clobber the event id and NOC would refuse the request with 400.
 * LINE pack previews ride the same entry point under the "pack:" event
 * prefix (parts.h); message events are Matrix ids and never start with it,
 * so the message-media path is untouched. Returns the path length, or 0
 * when the buffer is too small or the event is malformed; the output stays
 * NUL-terminated either way. */
size_t rf_media_request_path(char *out, size_t cap, const char *thread,
                             const char *event, int part)
{
  if (rf_pack_media_event_is(event))
    return rf_pack_media_path(out, cap, thread, event);
  size_t n = (size_t)snprintf(out, cap, "/api/mess/media?id=");
  if (n >= cap) return 0;
  url_encode(out + n, cap - n, thread);
  n = strlen(out);
  n += (size_t)snprintf(out + n, cap - n, "&event=");
  if (n >= cap) return 0;
  url_encode(out + n, cap - n, event);
  n = strlen(out);
  if (part >= 0 && n + 16 < cap)
    n += (size_t)snprintf(out + n, cap - n, "&part=%d", part);
  return n;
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
      static const char *const names[] = {
        "ACTION FAILED", "ACTION ACCEPTED", "ACTION OUTCOME UNKNOWN",
        "ACTION REJECTED"
      };
      if (!strcmp(kind, "statistics")) {
        int ok = rf_noc_statistics(&noc, &db, path);
        (void)snprintf(result, sizeof result, "%s",
                       ok ? "STATISTICS UPDATED" : "STATISTICS FAILED");
      } else if (!strcmp(kind, "packs")) {
        /* path carries the room; stage the catalog off-thread. */
        int ok = rf_noc_packs(&noc, &db, path);
        (void)snprintf(result, sizeof result, "%s",
                       ok ? "PACKS UPDATED" : "PACKS FAILED");
      } else if (!strcmp(kind, "pack-assets")) {
        /* path carries the room, body the pack id; stage its assets. */
        int ok = rf_noc_pack_assets(&noc, &db, path, body);
        (void)snprintf(result, sizeof result, "%s",
                       ok ? "PACK ASSETS UPDATED" : "PACK ASSETS FAILED");
      } else if (!strcmp(kind, "import-pack")) {
        /* path carries the room, body the pack id; gated private import. */
        int outcome = rf_noc_import_pack(&noc, &db, path, body);
        (void)snprintf(result, sizeof result, "%s",
                       (unsigned)outcome < sizeof names / sizeof names[0]
                         ? names[outcome] : "ACTION FAILED");
      } else {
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
    /* One artwork fetch per iteration: the UI prefetched the visible window,
     * the worker downloads and decodes off-thread, the render loop reaps. */
    SDL_LockMutex(w->lock);
    int fetch = w->m_req_n > 0 &&
                w->m_ready_n < (int)(sizeof w->m_ready / sizeof w->m_ready[0]);
    char req_thread[RF_ID_SIZE], req_event[512];
    int req_part = 0;
    if (fetch) {
      memcpy(req_thread, w->m_req[0].thread, sizeof req_thread);
      memcpy(req_event, w->m_req[0].event, sizeof req_event);
      req_part = w->m_req[0].part;
      for (int i = 1; i < w->m_req_n; ++i) w->m_req[i - 1] = w->m_req[i];
      w->m_req_n--;
    }
    SDL_UnlockMutex(w->lock);
    if (fetch) {
      /* 4096 keeps every encoded room/pack/asset triple (worst case ~3.8 KB)
       * inside the buffer, matching the pack catalog paths in noc_sync.c. */
      char path[4096];
      if (rf_media_request_path(path, sizeof path, req_thread, req_event,
                                req_part)) {
        RFResponse response = { 0 };
        if (rf_noc_request(&noc, path, NULL, &response) && response.status == 200 &&
            response.data) {
          unsigned char *rgba = NULL;
          int rw = 0, rh = 0;
          if (rf_media_decode((const unsigned char *)response.data, response.length,
                              8 * 1024 * 1024, &rgba, &rw, &rh)) {
            SDL_LockMutex(w->lock);
            if (w->m_ready_n < (int)(sizeof w->m_ready / sizeof w->m_ready[0])) {
              snprintf(w->m_ready[w->m_ready_n].thread, sizeof w->m_ready[0].thread,
                       "%s", req_thread);
              snprintf(w->m_ready[w->m_ready_n].event, sizeof w->m_ready[0].event,
                       "%s", req_event);
              w->m_ready[w->m_ready_n].part = req_part;
              w->m_ready[w->m_ready_n].rgba = rgba;
              w->m_ready[w->m_ready_n].w = rw;
              w->m_ready[w->m_ready_n].h = rh;
              w->m_ready_n++;
              rgba = NULL;
            }
            SDL_UnlockMutex(w->lock);
          }
          free(rgba);
        }
        rf_noc_response_free(&response);
      }
    }
    for (int i = 0; i < 20 && !SDL_AtomicGet(&w->stop); ++i) {
      SDL_Delay(100);
      SDL_LockMutex(w->lock);
      /* Wake early when the UI queues an action (packs, import) or an artwork
       * fetch so the picker and previews stay responsive instead of waiting
       * out the full inter-sync pause. */
      int changed = module != w->module || strcmp(selected, w->selected) ||
                    w->a_pending || w->m_req_n > 0;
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

int rf_noc_worker_media_request(RFNocWorker *w, const char *thread,
                                const char *event, int part)
{
  if (!w || !thread || !*thread || !event || !*event ||
      strlen(thread) >= RF_ID_SIZE || strlen(event) >= 512) return 0;
  int rc = 0;
  SDL_LockMutex(w->lock);
  for (int i = 0; i < w->m_req_n && !rc; ++i)
    if (!strcmp(w->m_req[i].thread, thread) && !strcmp(w->m_req[i].event, event) &&
        w->m_req[i].part == part) rc = 1;
  for (int i = 0; i < w->m_ready_n && !rc; ++i)
    if (!strcmp(w->m_ready[i].thread, thread) && !strcmp(w->m_ready[i].event, event) &&
        w->m_ready[i].part == part) rc = 1;
  if (!rc && w->m_req_n < (int)(sizeof w->m_req / sizeof w->m_req[0])) {
    snprintf(w->m_req[w->m_req_n].thread, sizeof w->m_req[0].thread, "%s", thread);
    snprintf(w->m_req[w->m_req_n].event, sizeof w->m_req[0].event, "%s", event);
    w->m_req[w->m_req_n].part = part;
    w->m_req_n++;
    rc = 1;
  }
  SDL_UnlockMutex(w->lock);
  return rc;
}

int rf_noc_worker_pack_media_request(RFNocWorker *w, const char *room,
                                     const char *pack, const char *asset)
{
  char event[RF_PACK_MEDIA_EVENT_SIZE];
  if (!w || !room || !*room ||
      rf_pack_media_event_of(event, sizeof event, pack, asset) != 0)
    return 0;
  return rf_noc_worker_media_request(w, room, event, 0);
}

int rf_noc_worker_media_take(RFNocWorker *w, char *thread, char *event,
                             int *part, unsigned char **rgba, int *width,
                             int *height)
{
  if (!w) return 0;
  SDL_LockMutex(w->lock);
  int rc = w->m_ready_n > 0;
  if (rc) {
    if (thread) snprintf(thread, RF_ID_SIZE, "%s", w->m_ready[0].thread);
    if (event) snprintf(event, 512, "%s", w->m_ready[0].event);
    if (part) *part = w->m_ready[0].part;
    if (rgba) *rgba = w->m_ready[0].rgba;
    if (width) *width = w->m_ready[0].w;
    if (height) *height = w->m_ready[0].h;
    for (int i = 1; i < w->m_ready_n; ++i) w->m_ready[i - 1] = w->m_ready[i];
    w->m_ready_n--;
  }
  SDL_UnlockMutex(w->lock);
  return rc;
}

void rf_noc_worker_close(RFNocWorker *w)
{
  if (!w) return;
  if (w->thread) {
    SDL_AtomicSet(&w->stop, 1);
    SDL_WaitThread(w->thread, NULL);
    curl_global_cleanup();
  }
  for (int i = 0; i < w->m_ready_n; ++i) free(w->m_ready[i].rgba);
  SDL_DestroyMutex(w->lock);
  OPENSSL_cleanse(w, sizeof *w);
  free(w);
}
