#define _POSIX_C_SOURCE 200809L
#include "media_storage.h"
#include "media_host.h"

#include <assert.h>
#include <glob.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static RFMediaCopy copy = {{"rec", "../opaque/video"}, {"rec", "rep"}, "one", "video/mp4", 4};

static RFMediaResult record(void *ctx, const char *id, const void *data, size_t n)
{
  ++*(int *)ctx;
  assert(!strcmp(id, "../☃/journal") && n == 3 && !memcmp(data, "new", n));
  return RF_MEDIA_BUSY;
}

// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-012, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-014, scope=line, role=Test)
static void native_publication_and_leases(void)
{
  RFMediaDisk *disk = NULL, *other = NULL;
  RFMediaFileState state = {0};
  RFMediaUsage usage = {0};
  RFMediaLease lease = {0}, missing = {0};
  assert(rf_media_disk_open(&disk, "profile/one") == RF_MEDIA_OK);
  assert(rf_media_disk_open(&other, "profile/one") == RF_MEDIA_BUSY && !other);
  assert(rf_media_disk_open(&other, "profile/two") == RF_MEDIA_OK);
  assert(rf_media_disk_stat(disk, &copy, &state) == RF_MEDIA_MISSING);
  assert(rf_media_disk_write(disk, &copy, 1, "ab", 2) != RF_MEDIA_OK);
  assert(rf_media_disk_write(disk, &copy, 0, "ab", 2) == RF_MEDIA_OK);
  assert(rf_media_disk_commit(disk, &copy) != RF_MEDIA_OK);
  assert(rf_media_lease_acquire("profile/one", &copy, &lease) == RF_MEDIA_MISSING);
  rf_media_disk_close(disk);
  /* An IPA update can preserve the cache but reset its permissions. */
  char root[PATH_MAX];
  int n=snprintf(root,sizeof root,"%s/refainery-media-v1",getenv("XDG_STATE_HOME"));
  assert(n>0 && (size_t)n<sizeof root);
  assert(!chmod(root,0777));
  assert(rf_media_disk_open(&disk,"profile/one")==RF_MEDIA_DENIED);
  assert(!chmod(root,0755));
  /* Model a power loss after payload sync but before offset publication. */
  char pattern[PATH_MAX];
  int length = snprintf(pattern, sizeof pattern, "%s/refainery-media-v1/*/copies/*/partial",
      getenv("XDG_STATE_HOME"));
  assert(length > 0 && (size_t)length < sizeof pattern);
  glob_t matches = {0};
  assert(!glob(pattern, 0, NULL, &matches) && matches.gl_pathc == 1);
  FILE *staged = fopen(matches.gl_pathv[0], "ab");
  assert(staged && fputs("bad tail", staged) >= 0 && fclose(staged) == 0);
  globfree(&matches);
  assert(rf_media_disk_open(&disk, "profile/one") == RF_MEDIA_OK);
  assert(rf_media_disk_stat(disk, &copy, &state) == RF_MEDIA_OK && state.bytes == 2 && !state.complete);
  assert(rf_media_disk_usage(disk, &usage) == RF_MEDIA_OK && usage.partial == 2 && !usage.committed);
  assert(rf_media_disk_write(disk, &copy, 2, "cd", 2) == RF_MEDIA_OK);
  assert(rf_media_disk_commit(disk, &copy) == RF_MEDIA_OK);
  assert(rf_media_disk_discard(disk, &copy) == RF_MEDIA_OK);
  assert(rf_media_disk_write(disk, &copy, 0, "XY", 2) != RF_MEDIA_OK);
  assert(rf_media_disk_usage(disk, &usage) == RF_MEDIA_OK && !usage.partial && usage.committed == 4);
  assert(rf_media_disk_stat(other, &copy, &state) == RF_MEDIA_MISSING);
  RFMediaCopy revised = copy;
  strcpy(revised.revision, "two");
  assert(rf_media_disk_remove(disk, &revised) == RF_MEDIA_OK);
  assert(rf_media_lease_acquire("profile/one", &copy, &lease) == RF_MEDIA_OK);
  assert(lease.path[0] == '/');
  assert(rf_media_disk_remove(disk, &copy) == RF_MEDIA_OK);
  assert(rf_media_lease_acquire("profile/one", &copy, &missing) == RF_MEDIA_MISSING && !missing.path);
  FILE *stream = fopen(lease.path, "rb");
  assert(stream);
  char data[4];
  assert(fread(data, 1, sizeof data, stream) == sizeof data && !memcmp(data, "abcd", 4));
  fclose(stream);
  assert(rf_media_disk_write(disk, &revised, 0, "1234", 4) == RF_MEDIA_OK);
  assert(rf_media_disk_commit(disk, &revised) == RF_MEDIA_OK);
  rf_media_lease_release(&lease);
  assert(!lease.path && !lease.token);
  assert(rf_media_disk_record_put(disk, "../☃/journal", "old", 3) == RF_MEDIA_OK);
  assert(rf_media_disk_record_put(disk, "../☃/journal", "new", 3) == RF_MEDIA_OK);
  rf_media_disk_close(disk);
  assert(rf_media_disk_open(&disk, "profile/one") == RF_MEDIA_OK);
  int seen = 0;
  assert(rf_media_disk_records(disk, record, &seen) == RF_MEDIA_BUSY && seen == 1);
  assert(rf_media_disk_record_remove(disk, "../☃/journal") == RF_MEDIA_OK);
  assert(rf_media_disk_record_remove(disk, "../☃/journal") == RF_MEDIA_OK);
  assert(rf_media_disk_records(disk, record, &seen) == RF_MEDIA_OK && seen == 1);
  rf_media_disk_close(disk);
  rf_media_disk_close(other);
}

static void event(void *ctx, const RFMediaPlayerEvent *e)
{
  assert(e->load_id == 2 || e->load_id == 3);
  *(RFMediaPlayerEvent *)ctx = *e;
}

// @relation(RF-SWT-MEDIA-HELM-014, RF-SWT-MEDIA-HELM-016, scope=line, role=Test)
static void host_events_are_deferred_and_load_scoped(void)
{
  RFMediaPlayer *p = NULL;
  RFMediaPlayerEvent last = {.load_id = 0};
  assert(rf_media_host_mount("profile/one") == RF_MEDIA_OK);
  assert(rf_media_player_open(&p, event, &last) == RF_MEDIA_OK);
  assert(rf_media_player_load(p, 1, &copy, 0) == RF_MEDIA_OK);
  rf_media_player_unload(p, 1);
  assert(rf_media_player_load(p, 2, &copy, 0) == RF_MEDIA_OK);
  assert(!last.load_id);
  rf_media_host_pump(0);
  assert(last.kind == RF_MEDIA_FAILED && last.error == RF_MEDIA_MISSING);
  rf_media_player_unload(p, 2);
  RFMediaCopy revised = copy;
  strcpy(revised.revision, "two");
  assert(rf_media_player_load(p, 3, &revised, 20) == RF_MEDIA_OK);
  assert(last.load_id == 2);
  rf_media_host_pump(0);
  assert(last.kind == RF_MEDIA_READY && last.load_id == 3 && last.position_ms == 20);
  assert(rf_media_player_control(p, 3, 1, &(RFMediaCommand){.kind = RF_MEDIA_PLAY}) == RF_MEDIA_OK);
  assert(last.kind == RF_MEDIA_READY);
  rf_media_host_pump(0);
  assert(last.kind == RF_MEDIA_STARTED && last.serial == 1);
  rf_media_host_pump(100);
  assert(last.kind == RF_MEDIA_POSITION && last.position_ms == 120 && !last.serial);
  rf_media_player_close(p);
  rf_media_host_pump(100);
  assert(last.position_ms == 120);
  assert(rf_media_host_mount(NULL) == RF_MEDIA_OK);
}

// @relation(RF-SWT-MEDIA-HELM-010, RF-SWT-MEDIA-HELM-013, RF-SWT-MEDIA-HELM-014, scope=line, role=Test)
static void failed_write_does_not_prune_and_truncated_copy_never_leases(void)
{
  RFMediaDisk *disk = NULL;
  RFMediaFileState state = {0};
  RFMediaCopy saved = copy;
  strcpy(saved.revision, "saved");
  assert(rf_media_disk_open(&disk, "space-fixture") == RF_MEDIA_OK);
  assert(rf_media_disk_write(disk, &saved, 0, "good", 4) == RF_MEDIA_OK);
  assert(rf_media_disk_commit(disk, &saved) == RF_MEDIA_OK);
  RFMediaCopy failing = copy;
  failing.bytes = 16;
  assert(rf_media_disk_write(disk, &failing, 0, "ab", 2) == RF_MEDIA_OK);
  pid_t child = fork();
  assert(child >= 0);
  if (!child) {
    struct rlimit limit = {8, 8};
    assert(signal(SIGXFSZ, SIG_IGN) != SIG_ERR && !setrlimit(RLIMIT_FSIZE, &limit));
    assert(rf_media_disk_write(disk, &failing, 2, "cdefghijklmnop", 14) == RF_MEDIA_SPACE);
    _exit(0);
  }
  int status;
  assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  assert(rf_media_disk_stat(disk, &saved, &state) == RF_MEDIA_OK && state.complete);
  assert(rf_media_disk_stat(disk, &failing, &state) == RF_MEDIA_OK && !state.complete && state.bytes == 2);
  assert(rf_media_disk_discard(disk, &failing) == RF_MEDIA_OK);
  RFMediaLease lease = {0}, missing = {0};
  assert(rf_media_lease_acquire("space-fixture", &saved, &lease) == RF_MEDIA_OK);
  assert(!truncate(lease.path, 2));
  assert(rf_media_disk_stat(disk, &saved, &state) == RF_MEDIA_CORRUPT);
  assert(rf_media_lease_acquire("space-fixture", &saved, &missing) == RF_MEDIA_CORRUPT && !missing.token);
  rf_media_lease_release(&lease);
  assert(rf_media_disk_remove(disk, &saved) == RF_MEDIA_OK);
  rf_media_disk_close(disk);
}

int main(void)
{
  failed_write_does_not_prune_and_truncated_copy_never_leases();
  native_publication_and_leases();
  host_events_are_deferred_and_load_scoped();
}
