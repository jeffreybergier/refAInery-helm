#ifndef RF_PODCAST_MEMORY_DISK_H
#define RF_PODCAST_MEMORY_DISK_H

/* Private to media_storage.c. The worker owns each mounted writer; a player
 * can acquire or release an immutable complete entry from another thread. */
// @relation(RF-SW-HELM-POD-002, scope=range_start, role=Implementation)
typedef struct RFMemoryCopy {
  struct RFMemoryCopy *next;
  RFMediaDisk *owner; /* NULL for an unlinked entry still leased */
  RFMediaCopy copy;
  size_t used, leases;
  int complete;
  unsigned char data[];
} RFMemoryCopy;

static pthread_mutex_t memory_mutex = PTHREAD_MUTEX_INITIALIZER;
static RFMemoryCopy *memory_copies;
static size_t memory_reserved;

static int is_stream(const RFMediaCopy *c)
{
  return !strncmp(c->representation.scope, "podcast-stream", sizeof c->representation.scope);
}

static int stream_valid(const RFMediaCopy *c)
{
  return !strncmp(c->item.scope, "podcast", sizeof c->item.scope) && c->bytes &&
      valid_text(c->item.id, sizeof c->item.id) &&
      valid_text(c->representation.id, sizeof c->representation.id) &&
      valid_text(c->revision, sizeof c->revision) && valid_text(c->mime, sizeof c->mime);
}

static int same_stream(const RFMediaCopy *a, const RFMediaCopy *b)
{
  return a->bytes == b->bytes && !strcmp(a->item.id, b->item.id) &&
      !strcmp(a->representation.id, b->representation.id) &&
      !strcmp(a->revision, b->revision) && !strcmp(a->mime, b->mime);
}

static void memory_unlink(RFMemoryCopy **slot)
{
  RFMemoryCopy *entry = *slot;
  *slot = entry->next;
  entry->owner = NULL;
  if (!entry->leases) {
    memory_reserved -= (size_t)entry->copy.bytes;
    free(entry);
  }
}

typedef enum { MS_STAT, MS_WRITE, MS_COMMIT, MS_DISCARD, MS_REMOVE } MemoryOp;

static RFMediaResult memory_op(RFMediaDisk *d, const RFMediaCopy *c, MemoryOp op,
    uint64_t offset, const void *data, size_t len, RFMediaFileState *out)
{
  if (!stream_valid(c)) return RF_MEDIA_INVALID;
  pthread_mutex_lock(&memory_mutex);
  RFMemoryCopy **slot = &memory_copies;
  while (*slot && ((*slot)->owner != d || !same_stream(&(*slot)->copy, c)))
    slot = &(*slot)->next;

  RFMemoryCopy *entry = *slot;
  RFMediaResult r = RF_MEDIA_OK;
  if (op == MS_DISCARD || op == MS_REMOVE) {
    if (entry && entry->complete == (op == MS_REMOVE)) memory_unlink(slot);
  } else if (op == MS_WRITE) {
    if ((entry && entry->complete) || offset != (entry ? entry->used : 0))
      r = RF_MEDIA_STALE;
    else if (!entry) {
      if (c->bytes > RF_PODCAST_STREAM_MAX - memory_reserved) r = RF_MEDIA_SPACE;
      else if (!(entry = calloc(1, sizeof *entry + (size_t)c->bytes))) r = RF_MEDIA_NOMEM;
      else {
        entry->copy = *c;
        entry->owner = d;
        *slot = entry;
        memory_reserved += (size_t)c->bytes;
      }
    }
    if (r == RF_MEDIA_OK) {
      memcpy(entry->data + entry->used, data, len);
      entry->used += len;
    }
  } else if (!entry) r = RF_MEDIA_MISSING;
  else if (op == MS_STAT) *out = (RFMediaFileState){entry->used, entry->complete};
  else if (entry->used != c->bytes) r = RF_MEDIA_STALE;
  else entry->complete = 1;
  pthread_mutex_unlock(&memory_mutex);
  return r;
}

static void memory_close(RFMediaDisk *d)
{
  pthread_mutex_lock(&memory_mutex);
  RFMemoryCopy **slot = &memory_copies;
  while (*slot) {
    if ((*slot)->owner == d) memory_unlink(slot);
    else slot = &(*slot)->next;
  }
  pthread_mutex_unlock(&memory_mutex);
}

static RFMediaResult memory_acquire(const char *ns, const RFMediaCopy *c, RFMediaLease *lease)
{
  if (!stream_valid(c) || !valid_text(ns, RF_MEDIA_ID_CAP)) return RF_MEDIA_INVALID;
  RFMediaResult r = RF_MEDIA_MISSING;
  pthread_mutex_lock(&memory_mutex);
  for (RFMemoryCopy *e = memory_copies; e; e = e->next) {
    if (e->complete && !strcmp(e->owner->ns, ns) && same_stream(&e->copy, c)) {
      ++e->leases;
      *lease = (RFMediaLease){.token = e, .memory = e->data};
      r = RF_MEDIA_OK;
      break;
    }
  }
  pthread_mutex_unlock(&memory_mutex);
  return r;
}

static void memory_release(RFMemoryCopy *entry)
{
  pthread_mutex_lock(&memory_mutex);
  --entry->leases;
  if (entry->owner) {
    RFMemoryCopy **slot = &memory_copies;
    while (*slot != entry) slot = &(*slot)->next;
    memory_unlink(slot);
  } else if (!entry->leases) {
    memory_reserved -= (size_t)entry->copy.bytes;
    free(entry);
  }
  pthread_mutex_unlock(&memory_mutex);
}
// @relation(RF-SW-HELM-POD-002, scope=range_end)
#endif
