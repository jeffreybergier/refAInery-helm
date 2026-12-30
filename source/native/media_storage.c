#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#include "media_storage.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

struct RFMediaDisk { char root[PATH_MAX], ns[RF_MEDIA_ID_CAP]; int writer; };

typedef struct Pin {
  uintptr_t next;
  int fd;
  char path[PATH_MAX];
} Pin;

static RFMediaResult io_error(void)
{
  switch (errno) {
    case ENOENT: return RF_MEDIA_MISSING;
    case ENOSPC: case EDQUOT: case EFBIG: return RF_MEDIA_SPACE;
    case EACCES: case EPERM: return RF_MEDIA_DENIED;
    case ENOMEM: return RF_MEDIA_NOMEM;
    case EWOULDBLOCK: return RF_MEDIA_BUSY;
    case ELOOP: case ENOTDIR: return RF_MEDIA_CORRUPT;
    default: return RF_MEDIA_IO;
  }
}

static int path_join(char out[PATH_MAX], const char *dir, const char *name)
{
  int n = snprintf(out, PATH_MAX, "%s/%s", dir, name);
  return n > 0 && n < PATH_MAX;
}

static int valid_text(const char *s, size_t cap)
{
  return s && *s && strnlen(s, cap) < cap;
}

#include "podcast_memory_disk.h"

/* Hash is only a directory locator. Every namespace, copy and record checks
 * the original identity; a collision cannot alias content or permit removal. */
static void locator(char name[17], const void *data, size_t len)
{
  const unsigned char *p = data;
  uint64_t hash = UINT64_C(14695981039346656037);
  while (len--) hash = (hash ^ *p++) * UINT64_C(1099511628211);
  snprintf(name, 17, "%016" PRIx64, hash);
}

static int locator_name(const char *name)
{
  return strlen(name) == 16 && strspn(name, "0123456789abcdef") == 16;
}

static RFMediaResult directory(const char *path, int create, int private)
{
  if (create && mkdir(path, 0700) && errno != EEXIST) return io_error();
  struct stat st;
  if ((private ? lstat(path, &st) : stat(path, &st)) != 0) return io_error();
  if (!S_ISDIR(st.st_mode)) return RF_MEDIA_CORRUPT;
  /* IPA upgrades can restore app-owned directories as 0755. Only foreign
   * writers could replace the entries we open underneath these directories. */
  if (private && (st.st_uid != geteuid() || (st.st_mode & 022))) return RF_MEDIA_DENIED;
  return RF_MEDIA_OK;
}

static RFMediaResult sync_fd(int fd)
{
  int rc;
  do rc = fsync(fd); while (rc && errno == EINTR);
  return rc ? io_error() : RF_MEDIA_OK;
}

static RFMediaResult sync_dir(const char *path)
{
  int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if (fd < 0) return io_error();
  RFMediaResult r = sync_fd(fd);
  close(fd);
  return r;
}

static RFMediaResult bytes_io(int fd, void *data, size_t len, int writing)
{
  unsigned char *p = data;
  while (len) {
    size_t step = len > RF_MEDIA_CHUNK_MAX ? RF_MEDIA_CHUNK_MAX : len;
    ssize_t n = writing ? write(fd, p, step) : read(fd, p, step);
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) return io_error();
    if (!n) return writing ? RF_MEDIA_IO : RF_MEDIA_CORRUPT;
    p += n;
    len -= (size_t)n;
  }
  return RF_MEDIA_OK;
}

static RFMediaResult fd_size(int fd, uint64_t *bytes)
{
  *bytes = 0;
  struct stat st;
  if (fstat(fd, &st)) return io_error();
  if (!S_ISREG(st.st_mode) || st.st_size < 0) return RF_MEDIA_CORRUPT;
  *bytes = (uint64_t)st.st_size;
  return RF_MEDIA_OK;
}

static RFMediaResult file_size(const char *path, uint64_t *bytes)
{
  *bytes = 0;
  struct stat st;
  if (lstat(path, &st)) return io_error();
  if (!S_ISREG(st.st_mode) || st.st_size < 0) return RF_MEDIA_CORRUPT;
  *bytes = (uint64_t)st.st_size;
  return RF_MEDIA_OK;
}

static RFMediaResult read_exact(const char *path, void *data, size_t n)
{
  int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return io_error();
  uint64_t size;
  RFMediaResult r = fd_size(fd, &size);
  if (r == RF_MEDIA_OK) r = size == n ? bytes_io(fd, data, n, 0) : RF_MEDIA_CORRUPT;
  close(fd);
  return r;
}

/* Only the namespace writer (or the profile lock for its identity) uses temp
 * names. Sync content before the rename and its containing directory after. */
static RFMediaResult put(const char *dir, const char *name, const void *header,
    size_t hlen, const void *body, size_t len)
{
  char dest[PATH_MAX], tmp[PATH_MAX];
  if (!path_join(dest, dir, name)) return RF_MEDIA_INVALID;
  int n = snprintf(tmp, sizeof tmp, "%s.tmp", dest);
  if (n < 0 || (size_t)n >= sizeof tmp) return RF_MEDIA_INVALID;
  if (unlink(tmp) && errno != ENOENT) return io_error();
  int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (fd < 0) return io_error();
  RFMediaResult r = bytes_io(fd, (void *)header, hlen, 1);
  if (r == RF_MEDIA_OK) r = bytes_io(fd, (void *)body, len, 1);
  if (r == RF_MEDIA_OK) r = sync_fd(fd);
  if (close(fd) && r == RF_MEDIA_OK) r = io_error();
  if (r == RF_MEDIA_OK && rename(tmp, dest)) r = io_error();
  if (r != RF_MEDIA_OK) { unlink(tmp); return r; }
  return sync_dir(dir);
}

static RFMediaResult erase(const char *dir, const char *name)
{
  char path[PATH_MAX];
  if (!path_join(path, dir, name)) return RF_MEDIA_INVALID;
  if (unlink(path) && errno != ENOENT) return io_error();
  return sync_dir(dir);
}

static RFMediaResult take_lock(const char *dir, const char *name, int flags, int create, int *out)
{
  char path[PATH_MAX];
  if (!path_join(path, dir, name)) return RF_MEDIA_INVALID;
  int fd = open(path, O_RDWR | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC | (create ? O_CREAT : 0), 0600);
  if (fd < 0) return io_error();
  uint64_t unused;
  RFMediaResult r = fd_size(fd, &unused);
  if (r == RF_MEDIA_OK) {
    int rc;
    do rc = flock(fd, flags); while (rc && errno == EINTR);
    if (rc) r = io_error();
  }
  if (r == RF_MEDIA_OK) *out = fd;
  else close(fd);
  return r;
}

static RFMediaResult root_path(char path[PATH_MAX], int create)
{
  const char *home = getenv("HOME");
  char parent[PATH_MAX];
#if defined(__APPLE__) && TARGET_OS_IPHONE
  if (!home || *home != '/' || !path_join(parent, home, "Library/Application Support"))
    return RF_MEDIA_INVALID;
#else
  const char *state = getenv("XDG_STATE_HOME");
  if (state && *state == '/') {
    if (strlen(state) >= sizeof parent) return RF_MEDIA_INVALID;
    strcpy(parent, state);
  } else {
    if (!home || *home != '/' || !path_join(parent, home, ".local")) return RF_MEDIA_INVALID;
    RFMediaResult r = directory(parent, create, 0);
    if (r != RF_MEDIA_OK) return r;
    if (!path_join(parent, home, ".local/state")) return RF_MEDIA_INVALID;
  }
#endif
  RFMediaResult r = directory(parent, create, 0);
  if (r != RF_MEDIA_OK) return r;
  if (!path_join(path, parent, "refainery-media-v1")) return RF_MEDIA_INVALID;
  r = directory(path, create, 1);
  if (r == RF_MEDIA_OK && create) r = sync_dir(parent);
  return r;
}

static RFMediaResult identity(const char *dir, const char *name, const void *value,
    size_t size, int create, const char *const children[])
{
  char path[PATH_MAX];
  unsigned char data[5 * RF_MEDIA_ID_CAP + 8] = {0};
  if (size > sizeof data || !path_join(path, dir, name)) return RF_MEDIA_INVALID;
  RFMediaResult r = read_exact(path, data, size);
  if (r == RF_MEDIA_MISSING && create) {
    /* Do not adopt existing data when its identity was externally lost. */
    for (size_t i = 0; children[i]; ++i) {
      struct stat st;
      if (!path_join(path, dir, children[i])) return RF_MEDIA_INVALID;
      if (!lstat(path, &st)) return RF_MEDIA_CORRUPT;
      if (errno != ENOENT) return io_error();
    }
    return put(dir, name, value, size, NULL, 0);
  }
  if (r != RF_MEDIA_OK) return r;
  return memcmp(data, value, size) ? RF_MEDIA_CORRUPT : RF_MEDIA_OK;
}

static RFMediaResult profile(const char *ns, char root[PATH_MAX], int create, int *lock)
{
  if (!valid_text(ns, RF_MEDIA_ID_CAP)) return RF_MEDIA_INVALID;
  char base[PATH_MAX], name[17];
  RFMediaResult r = root_path(base, create);
  if (r != RF_MEDIA_OK) return r;
  size_t n = strlen(ns) + 1;
  locator(name, ns, n);
  if (!path_join(root, base, name)) return RF_MEDIA_INVALID;
  r = directory(root, create, 1);
  if (r == RF_MEDIA_OK && create) r = sync_dir(base);
  if (r == RF_MEDIA_OK) r = take_lock(root, "publish", create ? LOCK_EX : LOCK_SH, create, lock);
  if (r != RF_MEDIA_OK) return r;
  const char *const children[] = {"copies", "records", "pins", NULL};
  r = identity(root, "namespace", ns, n, create, children);
  if (r != RF_MEDIA_OK) close(*lock);
  return r;
}

static void encode(unsigned char out[8], uint64_t value)
{
  for (size_t i = 8; i; ) { out[--i] = (unsigned char)value; value >>= 8; }
}

static uint64_t decode(const unsigned char in[8])
{
  uint64_t value = 0;
  for (size_t i = 0; i < 8; ++i) value = (value << 8) | in[i];
  return value;
}

#define COPY_ID_SIZE (5 * RF_MEDIA_ID_CAP + 8)

static RFMediaResult copy_dir(const char *root, const RFMediaCopy *c, char dir[PATH_MAX], int create)
{
  const char *fields[] = {c->item.scope, c->item.id, c->representation.scope,
                          c->representation.id, c->revision};
  unsigned char id[COPY_ID_SIZE] = {0};
  if (!c->bytes || c->bytes > INT64_MAX || !valid_text(c->mime, sizeof c->mime))
    return RF_MEDIA_INVALID;
  for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i) {
    if (!valid_text(fields[i], RF_MEDIA_ID_CAP)) return RF_MEDIA_INVALID;
    memcpy(id + i * RF_MEDIA_ID_CAP, fields[i], strlen(fields[i]));
  }
  encode(id + sizeof id - 8, c->bytes);
  char copies[PATH_MAX], name[17];
  locator(name, id, sizeof id);
  if (!path_join(copies, root, "copies") || !path_join(dir, copies, name)) return RF_MEDIA_INVALID;
  RFMediaResult r = directory(dir, create, 1);
  if (r == RF_MEDIA_OK && create) r = sync_dir(copies);
  const char *const children[] = {"complete", "partial", "offset", NULL};
  if (r == RF_MEDIA_OK) r = identity(dir, "identity", id, sizeof id, create, children);
  return r;
}

static RFMediaResult complete(const char *dir, uint64_t total)
{
  uint64_t size;
  char path[PATH_MAX];
  if (!path_join(path, dir, "complete")) return RF_MEDIA_INVALID;
  RFMediaResult r = file_size(path, &size);
  return r == RF_MEDIA_OK && size != total ? RF_MEDIA_CORRUPT : r;
}

static RFMediaResult partial(const char *dir, uint64_t total, uint64_t *bytes)
{
  char path[PATH_MAX];
  unsigned char offset[8] = {0};
  if (!path_join(path, dir, "offset")) return RF_MEDIA_INVALID;
  RFMediaResult r = read_exact(path, offset, sizeof offset);
  if (r != RF_MEDIA_OK) return r;
  uint64_t physical, n = decode(offset);
  if (!path_join(path, dir, "partial")) return RF_MEDIA_INVALID;
  r = file_size(path, &physical);
  if (r == RF_MEDIA_MISSING) return RF_MEDIA_CORRUPT;
  if (r != RF_MEDIA_OK) return r;
  if (!n || n > total || physical < n) return RF_MEDIA_CORRUPT;
  *bytes = n;
  return RF_MEDIA_OK;
}

static void reap_pins(const char *dir)
{
  DIR *scan = opendir(dir);
  if (!scan) return;
  struct dirent *ent;
  while ((ent = readdir(scan))) {
    if (strncmp(ent->d_name, "pin-", 4)) continue;
    int fd;
    if (take_lock(dir, ent->d_name, LOCK_EX | LOCK_NB, 0, &fd) == RF_MEDIA_OK) {
      char path[PATH_MAX];
      if (path_join(path, dir, ent->d_name)) unlink(path);
      close(fd);
    }
  }
  closedir(scan);
}

// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-013, scope=range_start, role=Implementation)
RFMediaResult rf_media_disk_open(RFMediaDisk **out, const char *ns)
{
  RFMediaDisk *d = malloc(sizeof *d);
  if (!d) return RF_MEDIA_NOMEM;
  int lock;
  RFMediaResult r = profile(ns, d->root, 1, &lock);
  if (r != RF_MEDIA_OK) { free(d); return r; }
  r = take_lock(d->root, "writer", LOCK_EX | LOCK_NB, 1, &d->writer);
  if (r == RF_MEDIA_OK) {
    char path[PATH_MAX];
    const char *dirs[] = {"copies", "records", "pins"};
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs && r == RF_MEDIA_OK; ++i)
      r = path_join(path, d->root, dirs[i]) ? directory(path, 1, 1) : RF_MEDIA_INVALID;
    if (r == RF_MEDIA_OK) { reap_pins(path); r = sync_dir(d->root); }
    if (r != RF_MEDIA_OK) close(d->writer);
  }
  close(lock);
  if (r != RF_MEDIA_OK) { free(d); return r; }
  strcpy(d->ns, ns);
  *out = d;
  return RF_MEDIA_OK;
}

// @relation(RF-SW-HELM-POD-002, scope=range_start, role=Implementation)
int64_t rf_podcast_available(RFMediaDisk *d)
{
  struct statvfs vfs;
  if (!d || fstatvfs(d->writer, &vfs)) return -1;
  uint64_t block = vfs.f_frsize ? vfs.f_frsize : vfs.f_bsize;
  uint64_t count = vfs.f_bavail;
  if (!block) return -1;
  return count > INT64_MAX / block ? INT64_MAX : (int64_t)(count * block);
}

#if !defined(__APPLE__) || !TARGET_OS_IPHONE
int rf_podcast_wifi(void) { return -1; }
#endif
int rf_podcast_persist(int request) { (void)request; return -1; }
// @relation(RF-SW-HELM-POD-002, scope=range_end)

RFMediaResult rf_media_disk_stat(RFMediaDisk *d, const RFMediaCopy *c, RFMediaFileState *out)
{
  if (is_stream(c)) return memory_op(d, c, MS_STAT, 0, NULL, 0, out);
  char dir[PATH_MAX];
  RFMediaResult r = copy_dir(d->root, c, dir, 0);
  if (r != RF_MEDIA_OK) return r;
  r = complete(dir, c->bytes);
  if (r == RF_MEDIA_OK) *out = (RFMediaFileState){c->bytes, 1};
  if (r != RF_MEDIA_MISSING) return r;
  uint64_t bytes;
  r = partial(dir, c->bytes, &bytes);
  if (r == RF_MEDIA_OK) *out = (RFMediaFileState){bytes, 0};
  return r;
}

RFMediaResult rf_media_disk_write(RFMediaDisk *d, const RFMediaCopy *c,
    uint64_t offset, const void *data, size_t len)
{
  if (!data || !len || len > RF_MEDIA_CHUNK_MAX || offset > c->bytes || len > c->bytes - offset)
    return RF_MEDIA_INVALID;
  if (is_stream(c)) return memory_op(d, c, MS_WRITE, offset, data, len, NULL);
  char dir[PATH_MAX], path[PATH_MAX];
  RFMediaResult r = copy_dir(d->root, c, dir, 1);
  if (r != RF_MEDIA_OK) return r;
  r = complete(dir, c->bytes);
  if (r != RF_MEDIA_MISSING) return r == RF_MEDIA_OK ? RF_MEDIA_STALE : r;
  uint64_t committed = 0;
  r = partial(dir, c->bytes, &committed);
  if (r != RF_MEDIA_OK && r != RF_MEDIA_MISSING) return r;
  if (offset != committed) return RF_MEDIA_STALE;
  if (!path_join(path, dir, "partial")) return RF_MEDIA_INVALID;
  int fd = open(path, O_WRONLY | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
  if (fd < 0) return io_error();
  uint64_t unused;
  r = fd_size(fd, &unused);
  /* A crash after syncing the payload but before publishing offset can leave
   * an unacknowledged tail. Never resume at the physical file size. */
  if (r == RF_MEDIA_OK && (ftruncate(fd, (off_t)offset) || lseek(fd, (off_t)offset, SEEK_SET) < 0))
    r = io_error();
  if (r == RF_MEDIA_OK) r = bytes_io(fd, (void *)data, len, 1);
  if (r == RF_MEDIA_OK) r = sync_fd(fd);
  if (close(fd) && r == RF_MEDIA_OK) r = io_error();
  if (r != RF_MEDIA_OK) return r;
  /* Make the payload entry durable before publishing an offset that names it. */
  r = sync_dir(dir);
  if (r != RF_MEDIA_OK) return r;
  unsigned char encoded[8];
  encode(encoded, offset + len);
  return put(dir, "offset", encoded, sizeof encoded, NULL, 0);
}

RFMediaResult rf_media_disk_commit(RFMediaDisk *d, const RFMediaCopy *c)
{
  if (is_stream(c)) return memory_op(d, c, MS_COMMIT, 0, NULL, 0, NULL);
  char dir[PATH_MAX], from[PATH_MAX], to[PATH_MAX];
  RFMediaResult r = copy_dir(d->root, c, dir, 0);
  if (r != RF_MEDIA_OK) return r;
  if (!path_join(from, dir, "partial") || !path_join(to, dir, "complete")) return RF_MEDIA_INVALID;
  int lock;
  r = take_lock(d->root, "publish", LOCK_EX, 0, &lock);
  if (r != RF_MEDIA_OK) return r;
  r = complete(dir, c->bytes);
  if (r == RF_MEDIA_MISSING) {
    uint64_t bytes, physical;
    r = partial(dir, c->bytes, &bytes);
    if (r == RF_MEDIA_OK && bytes != c->bytes) r = RF_MEDIA_STALE;
    if (r == RF_MEDIA_OK) r = file_size(from, &physical);
    if (r == RF_MEDIA_OK && physical != c->bytes) r = RF_MEDIA_CORRUPT;
    if (r == RF_MEDIA_OK && rename(from, to)) r = io_error();
  }
  if (r == RF_MEDIA_OK) {
    /* Persist publication before removing its recovery offset. */
    r = sync_dir(dir);
    if (r == RF_MEDIA_OK) r = erase(dir, "offset");
  }
  close(lock);
  return r;
}

RFMediaResult rf_media_disk_discard(RFMediaDisk *d, const RFMediaCopy *c)
{
  if (is_stream(c)) return memory_op(d, c, MS_DISCARD, 0, NULL, 0, NULL);
  char dir[PATH_MAX];
  RFMediaResult r = copy_dir(d->root, c, dir, 0);
  if (r == RF_MEDIA_MISSING) return RF_MEDIA_OK;
  if (r == RF_MEDIA_OK) r = erase(dir, "offset");
  return r == RF_MEDIA_OK ? erase(dir, "partial") : r;
}

RFMediaResult rf_media_disk_remove(RFMediaDisk *d, const RFMediaCopy *c)
{
  if (is_stream(c)) return memory_op(d, c, MS_REMOVE, 0, NULL, 0, NULL);
  char dir[PATH_MAX];
  RFMediaResult r = copy_dir(d->root, c, dir, 0);
  if (r == RF_MEDIA_MISSING) return RF_MEDIA_OK;
  if (r != RF_MEDIA_OK) return r;
  int lock;
  r = take_lock(d->root, "publish", LOCK_EX, 0, &lock);
  if (r != RF_MEDIA_OK) return r;
  char path[PATH_MAX];
  if (!path_join(path, dir, "complete")) r = RF_MEDIA_INVALID;
  else {
    struct stat st;
    if (!lstat(path, &st)) {
      /* A crash just after rename may leave an offset without a partial. */
      r = erase(dir, "offset");
      if (r == RF_MEDIA_OK) r = erase(dir, "complete");
    } else r = errno == ENOENT ? sync_dir(dir) : io_error();
  }
  close(lock);
  return r;
}

static RFMediaResult usage_one(const char *dir, RFMediaUsage *u)
{
  char path[PATH_MAX];
  unsigned char id[COPY_ID_SIZE] = {0};
  if (!path_join(path, dir, "identity")) return RF_MEDIA_INVALID;
  RFMediaResult r = read_exact(path, id, sizeof id);
  if (r == RF_MEDIA_MISSING || r == RF_MEDIA_CORRUPT) return RF_MEDIA_OK;
  if (r != RF_MEDIA_OK) return r;
  uint64_t expected = decode(id + sizeof id - 8), bytes = 0;
  uint64_t *sum = &u->committed;
  r = complete(dir, expected);
  if (r == RF_MEDIA_OK) bytes = expected;
  else if (r == RF_MEDIA_MISSING) {
    sum = &u->partial;
    r = partial(dir, expected, &bytes);
  }
  if (r == RF_MEDIA_MISSING || r == RF_MEDIA_CORRUPT) return RF_MEDIA_OK;
  if (r != RF_MEDIA_OK) return r;
  if (bytes > UINT64_MAX - *sum) return RF_MEDIA_CORRUPT;
  *sum += bytes;
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_disk_usage(RFMediaDisk *d, RFMediaUsage *out)
{
  char copies[PATH_MAX], dir[PATH_MAX];
  if (!path_join(copies, d->root, "copies")) return RF_MEDIA_INVALID;
  DIR *scan = opendir(copies);
  if (!scan) return io_error();
  RFMediaUsage u = {0};
  RFMediaResult r = RF_MEDIA_OK;
  while (r == RF_MEDIA_OK) {
    errno = 0;
    struct dirent *ent = readdir(scan);
    if (!ent) { if (errno) r = io_error(); break; }
    if (!locator_name(ent->d_name)) continue;
    if (!path_join(dir, copies, ent->d_name)) { r = RF_MEDIA_INVALID; break; }
    r = directory(dir, 0, 1);
    if (r == RF_MEDIA_OK) r = usage_one(dir, &u);
    if (r == RF_MEDIA_MISSING || r == RF_MEDIA_CORRUPT) r = RF_MEDIA_OK;
  }
  closedir(scan);
  if (r == RF_MEDIA_OK) *out = u;
  return r;
}
// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-013, scope=range_end)

static RFMediaResult record_header(int fd, char id[RF_MEDIA_ID_CAP], uint64_t *size)
{
  RFMediaResult r = fd_size(fd, size);
  if (r != RF_MEDIA_OK) return r;
  if (*size < RF_MEDIA_ID_CAP) return RF_MEDIA_CORRUPT;
  r = bytes_io(fd, id, RF_MEDIA_ID_CAP, 0);
  if (r == RF_MEDIA_OK && !valid_text(id, RF_MEDIA_ID_CAP)) r = RF_MEDIA_CORRUPT;
  *size -= RF_MEDIA_ID_CAP;
  return r;
}

static RFMediaResult record_path(RFMediaDisk *d, const char *id, char dir[PATH_MAX], char name[17])
{
  if (!valid_text(id, RF_MEDIA_ID_CAP) || !path_join(dir, d->root, "records")) return RF_MEDIA_INVALID;
  char path[PATH_MAX];
  locator(name, id, strlen(id) + 1);
  if (!path_join(path, dir, name)) return RF_MEDIA_INVALID;
  int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return io_error();
  char actual[RF_MEDIA_ID_CAP] = {0};
  uint64_t unused;
  RFMediaResult r = record_header(fd, actual, &unused);
  close(fd);
  return r == RF_MEDIA_OK && strcmp(id, actual) ? RF_MEDIA_CORRUPT : r;
}

RFMediaResult rf_media_disk_record_put(RFMediaDisk *d, const char *id, const void *data, size_t len)
{
  if (!data && len) return RF_MEDIA_INVALID;
  char dir[PATH_MAX], name[17], header[RF_MEDIA_ID_CAP] = {0};
  RFMediaResult r = record_path(d, id, dir, name);
  if (r != RF_MEDIA_OK && r != RF_MEDIA_MISSING) return r;
  memcpy(header, id, strlen(id));
  return put(dir, name, header, sizeof header, data, len);
}

RFMediaResult rf_media_disk_record_remove(RFMediaDisk *d, const char *id)
{
  char dir[PATH_MAX], name[17];
  RFMediaResult r = record_path(d, id, dir, name);
  if (r == RF_MEDIA_MISSING) return sync_dir(dir);
  return r == RF_MEDIA_OK ? erase(dir, name) : r;
}

RFMediaResult rf_media_disk_records(RFMediaDisk *d, RFMediaRecordFn visit, void *ctx)
{
  char dir[PATH_MAX], path[PATH_MAX];
  if (!visit || !path_join(dir, d->root, "records")) return RF_MEDIA_INVALID;
  DIR *scan = opendir(dir);
  if (!scan) return io_error();
  RFMediaResult r = RF_MEDIA_OK;
  while (r == RF_MEDIA_OK) {
    errno = 0;
    struct dirent *ent = readdir(scan);
    if (!ent) { if (errno) r = io_error(); break; }
    if (!locator_name(ent->d_name)) continue;
    if (!path_join(path, dir, ent->d_name)) { r = RF_MEDIA_INVALID; break; }
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { r = io_error(); break; }
    char id[RF_MEDIA_ID_CAP] = {0}, expected[17];
    uint64_t size;
    r = record_header(fd, id, &size);
    if (r == RF_MEDIA_OK) {
      locator(expected, id, strlen(id) + 1);
      if (strcmp(expected, ent->d_name) || size > SIZE_MAX) r = RF_MEDIA_CORRUPT;
    }
    void *data = NULL;
    if (r == RF_MEDIA_OK && !(data = malloc(size ? (size_t)size : 1))) r = RF_MEDIA_NOMEM;
    if (r == RF_MEDIA_OK) r = bytes_io(fd, data, (size_t)size, 0);
    close(fd);
    if (r == RF_MEDIA_OK) r = visit(ctx, id, data, (size_t)size);
    free(data);
  }
  closedir(scan);
  return r;
}

void rf_media_disk_close(RFMediaDisk *d)
{
  if (!d) return;
  memory_close(d);
  close(d->writer);
  free(d);
}

static pthread_once_t cleanup_once = PTHREAD_ONCE_INIT;
static _Atomic(uintptr_t) cleanup_list;
static int cleanup_pipe[2];
static int cleanup_ok;

static void *cleanup_main(void *unused)
{
  (void)unused;
  char wake[128];
  for (;;) {
    ssize_t n = read(cleanup_pipe[0], wake, sizeof wake);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return NULL;
    Pin *pins = (Pin *)atomic_exchange_explicit(&cleanup_list, 0, memory_order_acquire);
    while (pins) {
      Pin *next = (Pin *)pins->next;
      unlink(pins->path);
      close(pins->fd);
      free(pins);
      pins = next;
    }
  }
}

static void cleanup_start(void)
{
  pthread_t thread;
  pthread_attr_t attr;
  if (!atomic_is_lock_free(&cleanup_list) || pthread_attr_init(&attr)) return;
  if (!pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) && !pipe(cleanup_pipe)) {
    cleanup_ok = !fcntl(cleanup_pipe[0], F_SETFD, FD_CLOEXEC) &&
        !fcntl(cleanup_pipe[1], F_SETFD, FD_CLOEXEC) &&
        !fcntl(cleanup_pipe[1], F_SETFL, O_NONBLOCK) &&
        !pthread_create(&thread, &attr, cleanup_main, NULL);
    if (!cleanup_ok) { close(cleanup_pipe[0]); close(cleanup_pipe[1]); }
  }
  pthread_attr_destroy(&attr);
}

static RFMediaResult pin_file(const char *root, const char *complete_path, const char *mime, Pin *pin)
{
  char pins[PATH_MAX], scratch[PATH_MAX];
  if (!path_join(pins, root, "pins") || !path_join(scratch, pins, "pin-XXXXXX"))
    return RF_MEDIA_INVALID;
  int fd = mkstemp(scratch);
  if (fd < 0) return io_error();
  const char *suffix = !strcmp(mime, "video/mp4") ? ".mp4" : !strcmp(mime, "audio/mp4") ? ".m4a" :
      !strcmp(mime, "audio/mpeg") ? ".mp3" : !strcmp(mime, "audio/aac") ? ".aac" :
      !strcmp(mime, "audio/wav") ? ".wav" : !strcmp(mime, "audio/flac") ? ".flac" :
      !strcmp(mime, "audio/ogg") ? ".ogg" : !strcmp(mime, "audio/webm") ? ".webm" : "";
  int length = snprintf(pin->path, sizeof pin->path, "%s%s", scratch, suffix);
  close(fd);
  RFMediaResult r = length >= 0 && (size_t)length < sizeof pin->path ? RF_MEDIA_OK : RF_MEDIA_INVALID;
  if (unlink(scratch) && r == RF_MEDIA_OK) r = io_error();
  if (r != RF_MEDIA_OK) return r;
  if (link(complete_path, pin->path)) return io_error();
  const char *name = strrchr(pin->path, '/') + 1;
  r = take_lock(pins, name, LOCK_SH, 0, &pin->fd);
  if (r != RF_MEDIA_OK) unlink(pin->path);
  return r;
}

// @relation(RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-014, scope=range_start, role=Implementation)
RFMediaResult rf_media_lease_acquire(const char *ns, const RFMediaCopy *c, RFMediaLease *out)
{
  if (is_stream(c)) return memory_acquire(ns, c, out);
  char root[PATH_MAX], dir[PATH_MAX], path[PATH_MAX];
  int lock;
  RFMediaResult r = profile(ns, root, 0, &lock);
  if (r != RF_MEDIA_OK) return r;
  r = copy_dir(root, c, dir, 0);
  if (r == RF_MEDIA_OK) r = complete(dir, c->bytes);
  Pin *pin = NULL;
  if (r == RF_MEDIA_OK) {
    pthread_once(&cleanup_once, cleanup_start);
    if (!cleanup_ok) r = RF_MEDIA_IO;
    else if (!path_join(path, dir, "complete")) r = RF_MEDIA_INVALID;
    else if (!(pin = malloc(sizeof *pin))) r = RF_MEDIA_NOMEM;
    else r = pin_file(root, path, c->mime, pin);
  }
  close(lock);
  if (r != RF_MEDIA_OK) { free(pin); return r; }
  *out = (RFMediaLease){.path = pin->path, .token = pin};
  return RF_MEDIA_OK;
}

void rf_media_lease_release(RFMediaLease *lease)
{
  RFMediaLease old = *lease;
  *lease = (RFMediaLease){0};
  if (old.memory) { memory_release(old.token); return; }
  Pin *pin = old.token;
  if (!pin) return;
  /* Producers only push by address; the consumer atomically detaches the
   * whole list. A full wake pipe already guarantees a pending wakeup. */
  uintptr_t head = atomic_load_explicit(&cleanup_list, memory_order_relaxed);
  do pin->next = head;
  while (!atomic_compare_exchange_weak_explicit(&cleanup_list, &head, (uintptr_t)pin,
      memory_order_release, memory_order_relaxed));
  const char wake = 0;
  while (write(cleanup_pipe[1], &wake, 1) < 0 && errno == EINTR) {}
}
// @relation(RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-014, scope=range_end)

#if defined(__APPLE__) && TARGET_OS_IPHONE
RFMediaResult rf_ios_native_lease_acquire(const char *ns, const RFMediaCopy *copy, RFIOSMediaLease *out)
{
  RFMediaLease lease = {0};
  RFMediaResult r = rf_media_lease_acquire(ns, copy, &lease);
  if (r == RF_MEDIA_OK) *out = (RFIOSMediaLease){lease.path, lease.token, lease.memory};
  return r;
}

void rf_ios_native_lease_release(RFIOSMediaLease *lease)
{
  RFMediaLease pin = {lease->path, lease->token, lease->memory};
  *lease = (RFIOSMediaLease){0};
  rf_media_lease_release(&pin);
}
#endif
