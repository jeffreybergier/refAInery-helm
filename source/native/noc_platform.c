#include "noc_platform.h"
#include "noc_transport.h"

#include <SDL.h>
#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/crypto.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

int rf_noc_profile_load(RFNocProfile *w, const char *prefs)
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
  if (ok) {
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
    char ca[2048];
    if (ok && !strncmp(w->origin, "https://127.0.0.1:", 18) &&
        append(ca, sizeof ca, prefs, "fixture-ca.pem") && !access(ca, R_OK)) {
      ok = append(w->ca, sizeof w->ca, ca, "");
    }
  }
  w->writable = ok;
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
