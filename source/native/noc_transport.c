#include "noc_transport.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RF_BODY_MAX (8u * 1024u * 1024u)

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

int rf_noc_request(const RFNoc *noc, const char *path, const char *json,
                   RFResponse *response)
{
  return rf_noc_request_kind(noc, path, rf_noc_intent(path), json, response);
}

int rf_noc_request_kind(const RFNoc *noc, const char *path, const char *kind,
                        const char *json, RFResponse *response)
{
  if (!rf_noc_origin_valid(noc->origin) || !noc->ca || !*noc->ca || !noc->pat ||
      strlen(noc->pat) != 68 || strncmp(noc->pat, "rfn_", 4) ||
      strspn(noc->pat + 4, "0123456789abcdef") != 64 ||
      strncmp(path, "/api/", 5) || strpbrk(path, "\r\n #\\")) return 0;
  char url[10240];
  int length = snprintf(url, sizeof url, "%s%s", noc->origin, path);
  if (length < 0 || (size_t)length >= sizeof url) return 0;
  char auth[96];
  snprintf(auth, sizeof auth, "Authorization: Bearer %s", noc->pat);
  CURL *curl = curl_easy_init();
  if (!curl) return 0;
  struct curl_slist *headers = NULL;
  int ok = 0;
  int stream = !strcmp(path, "/api/sync") || !strncmp(path, "/api/sync?", 10);
  if (!header(&headers, auth) || !header(&headers, stream ?
      "Accept: text/event-stream" : "Accept: application/json")) goto done;
#define SET(option, value) if (curl_easy_setopt(curl, option, value) != CURLE_OK) goto done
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
  SET(CURLOPT_URL, url);
  SET(CURLOPT_HTTPHEADER, headers);
  SET(CURLOPT_PROXY, "");
  SET(CURLOPT_FOLLOWLOCATION, 0L);
  SET(CURLOPT_CAINFO, noc->ca);
  SET(CURLOPT_SSL_VERIFYPEER, 1L);
  SET(CURLOPT_SSL_VERIFYHOST, 2L);
  SET(CURLOPT_NOSIGNAL, 1L);
  SET(CURLOPT_CONNECTTIMEOUT_MS, 3500L);
  SET(CURLOPT_TIMEOUT_MS, stream ? 1800L : 8000L);
  SET(CURLOPT_WRITEFUNCTION, receive);
  RFDownload download={response,strstr(path,"format=doc-v1") && !strstr(path,"/api/rec/media?")
    ? 1048576u : RF_BODY_MAX};
  SET(CURLOPT_WRITEDATA, &download);
#undef SET
  CURLcode result = curl_easy_perform(curl);
  (void)curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response->status);
  ok = result == CURLE_OK || (stream && result == CURLE_OPERATION_TIMEDOUT &&
                              response->status == 200);
done:
  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);
  return ok;
}
