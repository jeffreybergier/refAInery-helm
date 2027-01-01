#include "noc_platform.h"
#include "../shared/file_handoff.h"
#include "noc_transport.h"
#include "bunk_auth.inc"

#include <emscripten.h>
#include <emscripten/threading.h>
#include "image_bridge.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define RF_BODY_MAX (8u * 1024u * 1024u)

RFFileResult rf_file_present(struct SDL_Window *window,const char *name,const unsigned char *data,
                             size_t n,int x,int y,int width,int height,int confirmed)
{
  (void)window; (void)x; (void)y; (void)width; (void)height;
  int result=EM_ASM_INT({
    if (Module.nocRevoked || !Module.downloadAttachment) return 0;
    const status=Module.downloadAttachment(UTF8ToString($0),HEAPU8.subarray($1,$1+$2),!!$3);
    return status==='started' ? 1 : status==='confirm' ? 2 : 0;
  },name,data,n,confirmed);
  return result==1 ? RF_FILE_DOWNLOADING : result==2 ? RF_FILE_CONFIRM : RF_FILE_FAILED;
}

EM_JS(void, rf_web_editor, (const char *draft, int x, int y, int w, int h,
                            int viewport_w, int viewport_h, int color, int limit, int search), {
  Module.editing(draft ? UTF8ToString(draft) : null, x, y, w, h, viewport_w, viewport_h, color, limit, !!search);
});

/* Observe once per frame. This covers initial load, typed fragments and
 * traversal without echoing our own pushState as inbound navigation. */
EM_JS(int, read_fragment, (char *url, int capacity), {
  const hash = location.hash;
  if (Module.lastFragment === hash) return 0;
  Module.lastFragment = hash;
  const path = hash.slice(1) || '/';
  if (lengthBytesUTF8(path) >= capacity) return -1;
  stringToUTF8(path,url,capacity);
  return 1;
});

int rf_web_location(char *url,int capacity)
{
#ifdef RF_SYSTEM_TEST
  if (EM_ASM_INT({ return Module.ignoreInputFragment(location.hash) ? 1 : 0; })) return 0;
#endif
  return read_fragment(url,capacity);
}

EM_JS(void, rf_web_history, (const char *url, int replace), {
  const hash = '#' + UTF8ToString(url);
  if (location.hash !== hash) {
    if (replace) history.replaceState(null,"",hash);
    else history.pushState(null,"",hash);
  }
  Module.lastFragment = hash;
});

void rf_web_choose_photo(unsigned token)
{ EM_ASM({ Module.choosePhoto($0); },token); }

void rf_web_observe_viewport(void)
{
  EM_ASM({ Module.observeViewport(); });
}

EM_JS(int, rf_noc_display_zone, (char *zone), {
  try {
    const name = Intl.DateTimeFormat().resolvedOptions().timeZone;
    if (!name || lengthBytesUTF8(name) >= 128) return 0;
    stringToUTF8(name, zone, 128);
    return 1;
  } catch { return 0; }
});

int rf_noc_profile_load(RFNocProfile *profile, const char *prefs)
{
  (void)prefs;
  if (!EM_ASM_INT({ return Module.nocEnabled ? 1 : 0; })) return 0;
  if (!EM_ASM_INT({ return Module.nocContext ? 1 : 0; })) return -1;
  /* The cookie never enters C. The mounted scope identifies this origin
   * and session; the JS transport sends it on every request. */
  if (!EM_ASM_INT({
    const scope = Module.nocContext.cacheScope;
    if (!scope || scope.length !== 64) return 0;
    stringToUTF8(scope, $0, 65);
    return 1;
  }, profile->origin)) return -1;
  // @relation(RF-SW-BUNK-SYNC, scope=line, role=Implementation)
  profile->bunk_session = EM_ASM_INT({ return Module.nocContext.bunk === true ? 1 : 0; });
  memcpy(profile->db, "/cache/helm.sqlite", sizeof "/cache/helm.sqlite");
  return 1;
}

void rf_noc_profile_clear(RFNocProfile *profile) { *profile = (RFNocProfile){0}; }
int rf_noc_platform_init(void) { return 1; }
void rf_noc_platform_shutdown(void) { }

void rf_noc_response_free(RFResponse *response)
{
  free(response->data);
  *response = (RFResponse){0};
}

/* The browser already manages connection reuse. */
void *rf_noc_reads_create(void) { return NULL; }
void rf_noc_reads_destroy(void *reads) { (void)reads; }

int rf_noc_request(const RFNoc *noc, const char *path, const char *json,
                   RFResponse *response)
{
  if (json && !strcmp(path, "/api/rec/control")) return 0; /* explicit rec-control only */
  return rf_noc_request_kind(noc, path, rf_noc_intent(path), json, response);
}

int rf_noc_request_kind(const RFNoc *noc, const char *path, const char *kind,
                        const char *json, RFResponse *response)
{
  (void)noc;
  if ((json && !kind) || strncmp(path, "/api/", 5) || strpbrk(path, "\r\n #\\") ||
      emscripten_is_main_runtime_thread()) return 0;

  size_t limit = rf_mail_download_path(path) ? RF_MAIL_TRANSFER :
    !strncmp(path, "/api/bunk/sync?", 15) ? 1048576u : RF_BODY_MAX;
  char *body = malloc(limit + 1);
  if (!body) return 0;
  /* The pthread waits here, never the render thread. The JS callback copies
   * bounded bytes and wakes this mailbox; JSON and SQLite stay in shared C. */
  uint32_t result[4] = {0}; /* done, HTTP status, byte count, transport OK */
  MAIN_THREAD_EM_ASM({
    Module.nocRequest(UTF8ToString($0), $1, $2, $3, $4 ? UTF8ToString($4) : null, $5 ? UTF8ToString($5) : null);
  }, path, body, limit, result, json, kind);
  while (!emscripten_atomic_load_u32(result)) emscripten_futex_wait(result, 0, 1000);
  response->status = result[1];
  observe_status(response->status);
  response->length = result[2];
  body[response->length] = '\0';
  /* Return unused staging space before decoding on the fixed WASM heap. */
  char *small = limit == RF_MAIL_TRANSFER ? realloc(body, response->length + 1) : NULL;
  response->data = small ? small : body;
  return (int)result[3];
}

#ifdef RF_WEB_MEDIA
// @relation(RF-SW-MEDIA-HELM-010, scope=range_start, role=Implementation)
_Static_assert(offsetof(RFNocMediaResponse, length) == 4 &&
               offsetof(RFNocMediaResponse, content_range) == 8 &&
               offsetof(RFNocMediaResponse, etag) == 104 &&
               offsetof(RFNocMediaResponse, content_type) == 236 &&
               offsetof(RFNocMediaResponse, content_length) == 364, "media HTTP layout");

int rf_noc_media_get(const RFNoc *noc, const char *path, const char *range,
                      const char *if_range, unsigned char *body, size_t cap,
                      RFNocMediaResponse *response, RFNocMediaCancelled cancelled, void *context)
{
  (void)noc; /* The browser uses the mounted cookie/cache-scope profile. */
  if (!path || strncmp(path, "/api/", 5) || strpbrk(path, "\r\n #\\") || !body || !response ||
      emscripten_is_main_runtime_thread() || (cancelled && cancelled(context))) return 0;
  unsigned char *staging = malloc(cap ? cap : 1);
  if (!staging) return 0;
  RFNocMediaResponse candidate = {0};
  uint32_t mailbox[3] = {0}; /* done, cancellation request, transport OK */
  MAIN_THREAD_EM_ASM({
    if (!Module.media) Atomics.store(Module.HEAP32, $4 >>> 2, 1);
    else Module.media.request(UTF8ToString($0), $1 ? UTF8ToString($1) : null,
      $2 ? UTF8ToString($2) : null, $3, $4, $5, $6);
  }, path, range, if_range, cap, mailbox, staging, &candidate);
  while (!emscripten_atomic_load_u32(mailbox)) {
    if (cancelled && cancelled(context)) emscripten_atomic_store_u32(mailbox + 1, 1);
    emscripten_futex_wait(mailbox, 0, 25);
  }
  const int ok = mailbox[2] && !emscripten_atomic_load_u32(mailbox + 1) &&
                 !(cancelled && cancelled(context)) && candidate.length <= cap;
  if (ok) {
    observe_status(candidate.status);
    memcpy(body, staging, candidate.length);
    *response = candidate;
  }
  free(staging);
  return ok;
}
// @relation(RF-SW-MEDIA-HELM-010, scope=range_end)
#endif
