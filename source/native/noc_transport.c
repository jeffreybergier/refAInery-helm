#include "noc_transport.h"
#include <curl/curl.h>
#include "bunk_auth.inc"
#include <stdio.h>
#include <strings.h>
#include <stdlib.h>
#include <string.h>

#define RF_BODY_MAX (8u * 1024u * 1024u)
#define RF_CONNECT_TIMEOUT_MS 10000L
#define RF_REQUEST_TIMEOUT_MS 30000L
#define RF_IMAGE_TIMEOUT_MS 45000L

int rf_noc_origin_valid(const char *origin)
{
  if (!origin || strncmp(origin, "https://", 8)) return 0;
  const char *host = origin + 8;
  const char *port = strchr(host, ':');
  size_t n = strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-");
  if (!n || n > 253 || host[n] != (port ? ':' : '\0')) return 0;
  if (!port) return 1;
  const char *digits = port + 1;
  n = strspn(digits, "0123456789");
  if (!n || n > 5 || digits[n]) return 0;
  long value = strtol(digits, NULL, 10);
  return value > 0 && value <= 65535 && value != 8000;
}

typedef struct {
  RFResponse *response;
  size_t limit;
} RFDownload;

static size_t receive(char *incoming, size_t size, size_t count, void *opaque)
{
  RFDownload *download=opaque;
  RFResponse *response=download->response;
  if (size && count > (download->limit - response->length) / size) return 0;
  size_t n = size * count;
  char *buffer = realloc(response->data, response->length + n + 1);
  if (!buffer) return 0;
  response->data = buffer;
  memcpy(buffer + response->length, incoming, n);
  response->length += n;
  buffer[response->length] = '\0';
  return n;
}

void rf_noc_response_free(RFResponse *response)
{
  free(response->data);
  *response = (RFResponse){0};
}

static int header(struct curl_slist **list, const char *value)
{
  struct curl_slist *next = curl_slist_append(*list, value);
  if (next) *list = next;
  return next != NULL;
}

static int endpoint(const RFNoc *noc, const char *path, char url[10240])
{
  if (!noc || !path || !rf_noc_origin_valid(noc->origin) || !noc->ca || !*noc->ca || !noc->pat ||
      strlen(noc->pat) != 68 || strncmp(noc->pat, "rfn_", 4) ||
      strspn(noc->pat + 4, "0123456789abcdef") != 64 ||
      strncmp(path, "/api/", 5) || strpbrk(path, "\r\n #\\")) return 0;
  int length = snprintf(url, 10240, "%s%s", noc->origin, path);
  return length >= 0 && length < 10240;
}

#define SET(option, value) do { if (curl_easy_setopt(curl, option, value) != CURLE_OK) goto done; } while (0)
#define SET_ENDPOINT(timeout) do { \
  SET(CURLOPT_URL, url); \
  SET(CURLOPT_HTTPHEADER, headers); \
  SET(CURLOPT_PROXY, ""); \
  SET(CURLOPT_FOLLOWLOCATION, 0L); \
  SET(CURLOPT_CAINFO, noc->ca); \
  SET(CURLOPT_SSL_VERIFYPEER, 1L); \
  SET(CURLOPT_SSL_VERIFYHOST, 2L); \
  SET(CURLOPT_NOSIGNAL, 1L); \
  SET(CURLOPT_CONNECTTIMEOUT_MS, RF_CONNECT_TIMEOUT_MS); \
  SET(CURLOPT_TIMEOUT_MS, (timeout)); \
} while (0)

void *rf_noc_reads_create(void) { return curl_easy_init(); }
void rf_noc_reads_destroy(void *reads) { if (reads) curl_easy_cleanup(reads); }

int rf_noc_request(const RFNoc *noc, const char *path, const char *json,
                   RFResponse *response)
{
  if (!path || (json && !strcmp(path, "/api/rec/control"))) return 0;
  return rf_noc_request_kind(noc, path, rf_noc_intent(path), json, response);
}

int rf_noc_request_kind(const RFNoc *noc, const char *path, const char *kind,
                        const char *json, RFResponse *response)
{
  char url[10240];
  if (!endpoint(noc, path, url) ||
      (json && (!kind || (!strcmp(path, "/api/rec/control") && strcmp(kind, "rec-control"))))) return 0;
  char auth[96];
  snprintf(auth, sizeof auth, "Authorization: Bearer %s", noc->pat);
  int stream = !strcmp(path, "/api/sync") || !strncmp(path, "/api/sync?", 10);
  int reuse = noc->reads && !json;
  CURL *curl = reuse ? noc->reads : curl_easy_init();
  if (!curl) return 0;
  struct curl_slist *headers = NULL;
  int ok = 0;
  if (!header(&headers, auth) || !header(&headers, stream ?
      "Accept: text/event-stream" : "Accept: application/json")) goto done;
  if (json) {
    char origin[300];
    snprintf(origin, sizeof origin, "Origin: %s", noc->origin);
    char request_header[64];
    if (snprintf(request_header, sizeof request_header,
                 "X-RefAInery-Request: %s", kind) < 0 || strlen(kind) > 16 ||
        !header(&headers, origin) ||
        !header(&headers, "Content-Type: application/json") ||
        !header(&headers, request_header)) goto done;
    SET(CURLOPT_POSTFIELDS, json);
  }
  SET_ENDPOINT(!strcmp(path,"/api/mess/send-image") ? RF_IMAGE_TIMEOUT_MS : RF_REQUEST_TIMEOUT_MS);
  SET(CURLOPT_WRITEFUNCTION, receive);
  RFDownload download={response,rf_mail_download_path(path) ? RF_MAIL_TRANSFER :
    !strncmp(path,"/api/bunk/sync?",15) ||
    (strstr(path,"format=doc-v1") && !strstr(path,"/api/rec/media?"))
    ? 1048576u : RF_BODY_MAX};
  SET(CURLOPT_WRITEDATA, &download);
  CURLcode result = curl_easy_perform(curl);
  (void)curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response->status);
  observe_status(response->status);
  ok = result == CURLE_OK;
done:
  /* Drop callbacks, headers and all per-request options before their storage
   * goes away. Only the connection cache survives between worker reads. */
  if (reuse) curl_easy_reset(curl);
  else curl_easy_cleanup(curl);
  curl_slist_free_all(headers);
  return ok;
}

// @relation(RF-SW-MEDIA-HELM-010, scope=range_start, role=Implementation)
typedef struct {
  RFNocMediaResponse result;
  unsigned char *bytes;
  size_t cap;
  unsigned seen;
  int headers_done;
  RFNocMediaCancelled cancelled;
  void *context;
} MediaTransfer;

static size_t media_body(char *input, size_t size, size_t count, void *opaque)
{
  MediaTransfer *t = opaque;
  if (size && count > (t->cap - t->result.length) / size) return 0;
  size_t n = size * count;
  memcpy(t->bytes + t->result.length, input, n);
  t->result.length += n;
  return n;
}

static size_t media_header(char *input, size_t size, size_t count, void *opaque)
{
  MediaTransfer *t = opaque;
  size_t n = size * count; /* libcurl supplies size=1 for header lines. */
  if (n >= 5 && !memcmp(input,"HTTP/",5)) {
    t->result = (RFNocMediaResponse){0};
    t->seen = 0;
    t->headers_done = 0;
    return n;
  }
  if (t->headers_done) return n; /* trailers cannot supply representation validators */
  if ((n == 2 && !memcmp(input, "\r\n", 2)) || (n == 1 && *input == '\n')) {
    t->headers_done = 1;
    return n;
  }
  if (n && (*input == ' ' || *input == '\t')) return 0; /* no folded headers */
  const char *colon = memchr(input, ':', n);
  if (!colon) return n;
  char encoding[16] = {0};
  struct { const char *name; char *out; size_t cap; } fields[] = {
    {"Content-Range", t->result.content_range, sizeof t->result.content_range},
    {"ETag", t->result.etag, sizeof t->result.etag},
    {"Content-Type", t->result.content_type, sizeof t->result.content_type},
    {"Content-Length", t->result.content_length, sizeof t->result.content_length},
    {"Content-Encoding", encoding, sizeof encoding}
  };
  for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i) {
    size_t name = (size_t)(colon - input);
    if (name != strlen(fields[i].name) || strncasecmp(input, fields[i].name, name)) continue;
    const char *start = colon + 1, *end = input + n;
    while (start < end && (*start == ' ' || *start == '\t')) ++start;
    while (end > start && end[-1] && strchr(" \t\r\n", end[-1])) --end;
    size_t len = (size_t)(end - start);
    if (len >= fields[i].cap) return 0;
    for (size_t k = 0; k < len; ++k)
      if ((unsigned char)start[k] < 32 || (unsigned char)start[k] == 127) return 0;
    if (fields[i].out == encoding) return len == 8 && !strncasecmp(start, "identity", 8) ? n : 0;
    unsigned bit = 1u << i;
    if ((t->seen & bit) && (strlen(fields[i].out) != len || memcmp(fields[i].out, start, len))) return 0;
    memcpy(fields[i].out, start, len);
    fields[i].out[len] = 0;
    t->seen |= bit;
    break;
  }
  return n;
}

/* Legacy iOS also builds against libcurl versions predating XFERINFO. */
#if LIBCURL_VERSION_NUM >= 0x072000
static int media_xfer(void *opaque, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
#else
static int media_progress(void *opaque, double a, double b, double c, double d)
#endif
{
  MediaTransfer *t = opaque;
  (void)a; (void)b; (void)c; (void)d;
  return t->cancelled && t->cancelled(t->context);
}

static int media_request_header(struct curl_slist **headers, const char *name, const char *value)
{
  char line[192];
  if (!value) return 1;
  for (const unsigned char *p = (const unsigned char *)value; *p; ++p)
    if (*p < 32 || *p >= 127) return 0;
  int n = snprintf(line, sizeof line, "%s: %s", name, value);
  return n > 0 && (size_t)n < sizeof line && header(headers, line);
}

/* Worker-constructed media routes use literal path segments; IDs are query
 * values. Never let libcurl or a server normalize a request out of /api/. */
static int media_path(const char *path)
{
  static const char route[]="/ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";
  if (!path || strspn(path,route)!=strcspn(path,"?")) return 0;
  for (const unsigned char *p=(const unsigned char *)path;*p;++p)
    if (*p<=32 || *p>=127) return 0;
  return 1;
}

int rf_noc_media_get(const RFNoc *noc, const char *path, const char *range,
    const char *if_range, unsigned char *body, size_t cap, RFNocMediaResponse *response,
    RFNocMediaCancelled cancelled, void *context)
{
  char url[10240];
  if (!media_path(path) || !endpoint(noc, path, url) || !body || !response ||
      (cancelled && cancelled(context))) return 0;
  MediaTransfer t = {.cap=cap, .cancelled=cancelled, .context=context};
  t.bytes = malloc(cap ? cap : 1);
  CURL *curl = t.bytes ? curl_easy_init() : NULL;
  struct curl_slist *headers = NULL;
  int ok = 0;
  if (!curl) goto done;
  char auth[96];
  snprintf(auth, sizeof auth, "Authorization: Bearer %s", noc->pat);
  if (!header(&headers, auth) || !header(&headers, "Accept-Encoding: identity") ||
      !media_request_header(&headers, "Range", range) ||
      !media_request_header(&headers, "If-Range", if_range)) goto done;
  SET_ENDPOINT(RF_REQUEST_TIMEOUT_MS);
  SET(CURLOPT_HTTP_CONTENT_DECODING, 0L);
  SET(CURLOPT_WRITEFUNCTION, media_body);
  SET(CURLOPT_WRITEDATA, &t);
  SET(CURLOPT_HEADERFUNCTION, media_header);
  SET(CURLOPT_HEADERDATA, &t);
  SET(CURLOPT_NOPROGRESS, 0L);
#if LIBCURL_VERSION_NUM >= 0x072000
  SET(CURLOPT_XFERINFOFUNCTION, media_xfer);
  SET(CURLOPT_XFERINFODATA, &t);
#else
  SET(CURLOPT_PROGRESSFUNCTION, media_progress);
  SET(CURLOPT_PROGRESSDATA, &t);
#endif
  if (curl_easy_perform(curl) != CURLE_OK || (cancelled && cancelled(context)) ||
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &t.result.status) != CURLE_OK || !t.result.status) goto done;
  observe_status(t.result.status);
  memcpy(body, t.bytes, t.result.length);
  *response = t.result;
  ok = 1;
done:
  curl_slist_free_all(headers);
  if (curl) curl_easy_cleanup(curl);
  free(t.bytes);
  return ok;
}
// @relation(RF-SW-MEDIA-HELM-010, scope=range_end)
