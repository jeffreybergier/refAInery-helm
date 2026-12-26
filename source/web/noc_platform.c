#include "noc_platform.h"
#include "noc_transport.h"

#include <emscripten.h>
#include <emscripten/threading.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define RF_BODY_MAX (8u * 1024u * 1024u)

void rf_web_editing(int active)
{
  EM_ASM({ Module.editing($0); }, active);
}

/* RF_FIELD uses 12/8/15 padding and 14px type with 19px line spacing.
 * Anchor the real input at the start of the marked text. The browser tracks
 * the caret within the active composition itself. */
EM_JS(void, rf_web_ime_rect, (const char *preview, size_t caret, int x, int y,
                              int width, int viewport_w, int viewport_h), {
  const field = Module.field;
  if (!field || !viewport_w || !viewport_h) return;
  const lines = (caret ? UTF8ToString(preview, caret) : "").split("\n");
  const ctx = Module.imeMeasure || (Module.imeMeasure = document.createElement("canvas").getContext("2d"));
  ctx.font = "400 14px system-ui, sans-serif";
  const advance = ctx.measureText(lines[lines.length - 1]).width;
  const left = Math.max(0, Math.min(viewport_w - 1, x + 12 + advance, x + width - 15));
  field.style.left = (100 * left / viewport_w) + "%";
  field.style.top = (100 * (y + 8 + 19 * (lines.length - 1)) / viewport_h) + "%";
  field.style.width = (100 * Math.max(1, Math.min(viewport_w, x + width - 15) - left) / viewport_w) + "%";
});

void rf_web_observe_viewport(void)
{
  EM_ASM({ Module.observeViewport(); });
}

int rf_noc_profile_load(RFNocProfile *profile, const char *prefs)
{
  (void)prefs;
  if (!EM_ASM_INT({ return Module.nocEnabled ? 1 : 0; })) return 0;
  if (!EM_ASM_INT({ return Module.nocContext ? 1 : 0; })) return -1;
  profile->writable = EM_ASM_INT({ return Module.nocContext.writes === true ? 1 : 0; });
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

int rf_noc_request(const RFNoc *noc, const char *path, const char *json,
                   RFResponse *response)
{
  return rf_noc_request_kind(noc, path, rf_noc_intent(path), json, response);
}

int rf_noc_request_kind(const RFNoc *noc, const char *path, const char *kind,
                        const char *json, RFResponse *response)
{
  (void)noc;
  if ((json && !kind) || strncmp(path, "/api/", 5) || strpbrk(path, "\r\n #\\") ||
      emscripten_is_main_runtime_thread()) return 0;

  char *body = malloc(RF_BODY_MAX + 1);
  if (!body) return 0;
  /* The pthread waits here, never the render thread. The JS callback copies
   * bounded bytes and wakes this mailbox; JSON and SQLite stay in shared C. */
  uint32_t result[4] = {0}; /* done, HTTP status, byte count, transport OK */
  MAIN_THREAD_EM_ASM({
    Module.nocRequest(UTF8ToString($0), $1, $2, $3, $4 ? UTF8ToString($4) : null, $5 ? UTF8ToString($5) : null);
  }, path, body, RF_BODY_MAX, result, json, kind);
  while (!emscripten_atomic_load_u32(result)) emscripten_futex_wait(result, 0, 1000);
  response->status = result[1];
  response->length = result[2];
  response->data = body;
  body[response->length] = '\0';
  return (int)result[3];
}
