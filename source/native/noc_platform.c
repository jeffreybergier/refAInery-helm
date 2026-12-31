#include "noc_platform.h"
#include "noc_transport.h"

#include <SDL.h>
#include <curl/curl.h>
#include <cJSON.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/crypto.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <time.h>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

int rf_noc_display_zone(char zone[128])
{
  tzset();
#ifdef __APPLE__
  CFTimeZoneResetSystem();
  CFTimeZoneRef current=CFTimeZoneCopySystem();
  if (!current) return 0;
  int ok=CFStringGetCString(CFTimeZoneGetName(current),zone,128,kCFStringEncodingUTF8);
  CFRelease(current);
  return ok;
#else
  const char *name=getenv("TZ");
  char link[1024];
  if (!name) {
    ssize_t n=readlink("/etc/localtime",link,sizeof link-1);
    if (n<=0) return 0;
    link[n]=0;
    name=link;
  }
  const char *root=strstr(name,"/zoneinfo/");
  if (root) name=root+10;
  if (*name==':') ++name;
  if (!*name || !strcmp(name,"UTC0")) name="UTC";
  if (strlen(name)>=128 || *name=='/') return 0;
  strcpy(zone,name);
  return 1;
#endif
}

static int append(char *out, size_t size, const char *prefix, const char *name)
{
  int n = snprintf(out, size, "%s%s", prefix, name);
  return n > 0 && (size_t)n < size;
}

int rf_noc_profile_set(RFNocProfile *w, const char *origin, const char *pat)
{
  if (!origin || !pat || strlen(pat) != 68 || strncmp(pat, "rfn_", 4) ||
      strspn(pat + 4, "0123456789abcdef") != 64) return 0;
  size_t n = strlen(origin);
  if (n && origin[n-1] == '/') --n;
  if (n >= sizeof w->origin) return 0;
  memcpy(w->origin, origin, n);
  w->origin[n] = 0;
  if (!rf_noc_origin_valid(w->origin)) return 0;
  memcpy(w->pat, pat, sizeof w->pat);
  return 1;
}

long rf_noc_profile_check(const RFNocProfile *w, const char *ca)
{
  if (!rf_noc_platform_init()) return 0;
  RFNoc noc = {w->origin, w->pat, ca, NULL};
  RFResponse response = {0};
  long status = 0;
  if (rf_noc_request(&noc, "/api/status", NULL, &response)) {
    status = response.status;
    if (status == 200) {
      cJSON *body = response.data ? cJSON_Parse(response.data) : NULL;
      if (!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(body, "available"))) status = 0;
      cJSON_Delete(body);
    }
  }
  rf_noc_response_free(&response);
  rf_noc_platform_shutdown();
  return status;
}

#ifndef RF_IOS_ACCOUNT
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

static int file_credentials(RFNocProfile *w, const char *prefs)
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
  int ok = line(file, w->origin, sizeof w->origin) &&
    line(file, w->pat, sizeof w->pat) &&
    rf_noc_origin_valid(w->origin) && strlen(w->pat) == 68 &&
    !strncmp(w->pat, "rfn_", 4) && strspn(w->pat + 4, "0123456789abcdef") == 64;
  char mode[32];
  if (ok && !feof(file)) {
    int c = fgetc(file);
    if (c != EOF) {
      ungetc(c, file);
      /* Accept the previous optional marker for existing profiles. */
      ok = line(file, mode, sizeof mode) && !strcmp(mode, "mess-text") && fgetc(file) == EOF;
    }
  }
  if (ferror(file)) ok = 0;
  fclose(file);
  return ok ? 1 : -1;
}
#endif

int rf_noc_profile_load(RFNocProfile *w, const char *prefs)
{
#ifdef RF_IOS_ACCOUNT
  int ok = rf_ios_credentials(w);
#else
  int ok = file_credentials(w, prefs);
#endif
  if (ok <= 0) return ok;
  {
    char auth_scope[sizeof w->origin + sizeof w->pat + 1], name[80];
    unsigned char digest[SHA256_DIGEST_LENGTH];
    snprintf(auth_scope, sizeof auth_scope, "%s|%s", w->origin, w->pat);
    SHA256((const unsigned char *)auth_scope, strlen(auth_scope), digest);
    OPENSSL_cleanse(auth_scope, sizeof auth_scope);
    for (size_t i = 0; i < sizeof digest; ++i) snprintf(name + 2 * i, 3, "%02x", digest[i]);
    memcpy(name + 2 * sizeof digest, ".sqlite", 8);
    char *base = SDL_GetBasePath();
    ok = append(w->db, sizeof w->db, prefs, name) &&
         base && append(w->ca, sizeof w->ca, base, "cacert.pem");
    SDL_free(base);
#ifndef RF_IOS_ACCOUNT
    char ca[2048];
    if (ok && !strncmp(w->origin, "https://127.0.0.1:", 18) &&
        append(ca, sizeof ca, prefs, "fixture-ca.pem") && !access(ca, R_OK)) {
      ok = append(w->ca, sizeof w->ca, ca, "");
    }
#endif
  }
  return ok ? 1 : -1;
}

void rf_noc_profile_clear(RFNocProfile *profile)
{
  OPENSSL_cleanse(profile, sizeof *profile);
}

int rf_noc_platform_init(void)
{
  return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
}

void rf_noc_platform_shutdown(void) { curl_global_cleanup(); }
