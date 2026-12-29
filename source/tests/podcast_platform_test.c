#include "media_storage.h"
#include <assert.h>
#include <string.h>

// @relation(RF-SWT-REC-POD-002, scope=range_start, role=Test)
int main(void)
{
  RFMediaDisk *a = NULL, *b = NULL;
  RFMediaCopy copy = {.item = {"podcast", "canonical"},
      .representation = {"podcast-stream", "reference"}, .revision = "v1",
      .bytes = 4, .mime = "audio/mpeg"};
  RFMediaFileState state;
  RFMediaLease lease = {0}, missing = {0};
  RFMediaUsage usage;
  assert(rf_media_disk_open(&a, "a") == RF_MEDIA_OK);
  assert(rf_media_disk_open(&b, "b") == RF_MEDIA_OK);
  assert(rf_media_disk_write(a, &copy, 1, "x", 1) == RF_MEDIA_STALE);
  assert(rf_media_disk_write(a, &copy, 0, "ab", 2) == RF_MEDIA_OK);
  assert(rf_media_disk_stat(a, &copy, &state) == RF_MEDIA_OK);
  assert(state.bytes == 2 && !state.complete);
  assert(rf_media_disk_stat(b, &copy, &state) == RF_MEDIA_MISSING);
  assert(rf_media_lease_acquire("a", &copy, &lease) == RF_MEDIA_MISSING);
  assert(rf_media_disk_commit(a, &copy) == RF_MEDIA_STALE);
  assert(rf_media_disk_write(a, &copy, 2, "cd", 2) == RF_MEDIA_OK);
  assert(rf_media_disk_commit(a, &copy) == RF_MEDIA_OK);
  assert(rf_media_disk_stat(a, &copy, &state) == RF_MEDIA_OK && state.complete);
  assert(rf_media_disk_usage(a, &usage) == RF_MEDIA_OK && !usage.committed && !usage.partial);
  assert(rf_media_lease_acquire("b", &copy, &lease) == RF_MEDIA_MISSING);
  assert(rf_media_lease_acquire("a", &copy, &lease) == RF_MEDIA_OK);
  assert(!lease.path && !memcmp(lease.memory, "abcd", 4));

  RFMediaCopy big = copy;
  strcpy(big.revision, "big");
  big.bytes = 32u * 1024u * 1024u;
  assert(rf_media_disk_write(b, &big, 0, "x", 1) == RF_MEDIA_SPACE);
  assert(rf_media_disk_remove(a, &copy) == RF_MEDIA_OK);
  assert(rf_media_lease_acquire("a", &copy, &missing) == RF_MEDIA_MISSING);
  assert(!memcmp(lease.memory, "abcd", 4));
  assert(rf_media_disk_write(b, &big, 0, "x", 1) == RF_MEDIA_SPACE);
  rf_media_lease_release(&lease);
  assert(rf_media_disk_write(b, &big, 0, "x", 1) == RF_MEDIA_OK);
  rf_media_disk_close(b);
  assert(rf_media_disk_open(&b, "b") == RF_MEDIA_OK);
  assert(rf_media_disk_stat(b, &big, &state) == RF_MEDIA_MISSING);
  ++big.bytes;
  assert(rf_media_disk_write(b, &big, 0, "x", 1) == RF_MEDIA_SPACE);

  assert(rf_media_disk_write(b, &copy, 0, "test", 4) == RF_MEDIA_OK);
  assert(rf_media_disk_commit(b, &copy) == RF_MEDIA_OK);
  assert(rf_media_lease_acquire("b", &copy, &lease) == RF_MEDIA_OK);
  rf_media_lease_release(&lease);
  assert(rf_media_disk_stat(b, &copy, &state) == RF_MEDIA_MISSING);

  strcpy(copy.representation.scope, "podcast");
  assert(rf_media_disk_write(b, &copy, 0, "disk", 4) == RF_MEDIA_OK);
  assert(rf_media_disk_commit(b, &copy) == RF_MEDIA_OK);
  rf_media_disk_close(b);
  assert(rf_media_disk_open(&b, "b") == RF_MEDIA_OK);
  assert(rf_media_lease_acquire("b", &copy, &lease) == RF_MEDIA_OK);
  assert(lease.path && !lease.memory);
  rf_media_lease_release(&lease);
  assert(rf_podcast_wifi() == -1 && rf_podcast_persist(1) == -1);
  assert(rf_podcast_available(b) >= 0);
  rf_media_disk_close(a);
  rf_media_disk_close(b);
  return 0;
}
// @relation(RF-SWT-REC-POD-002, scope=range_end)
