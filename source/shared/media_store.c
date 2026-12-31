#include "media_store.h"
#include "noc_assets.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef enum { READ_PLAIN, READ_LOCAL, READ_PLAYLIST, READ_SHAPES } ReadShape;

struct RFMediaStore {
  sqlite3 *db;
  RFMediaDisk *disk;
  sqlite3_stmt *get[READ_SHAPES], *page[READ_SHAPES], *item_job, *video_count, *video_window;
  int staging, schema_version, schema_known, indexed, assets_ready;
};

/* The SQLite replica is disposable. Its indexed relationship/order columns
 * are independent of the versioned, field-wise normalized row payload. The
 * durable record format has its own version and never stores C struct bytes. */
typedef struct {
  unsigned char *out;
  const unsigned char *in;
  size_t used, cap;
  int bad;
} Codec;

enum { PAYLOAD_MAX = 32768, SEEK_MAX = 8 + 2 * RF_MEDIA_ID_CAP };

static int valid_utf8(const unsigned char *p, size_t n)
{
  while (n) {
    unsigned c = *p++;
    --n;
    if (c < 0x80) { if (!c) return 0; continue; }
    size_t more;
    unsigned low = 0x80, high = 0xbf;
    if (c >= 0xc2 && c <= 0xdf) more = 1;
    else if (c >= 0xe0 && c <= 0xef) {
      more = 2;
      if (c == 0xe0) low = 0xa0;
      if (c == 0xed) high = 0x9f;
    } else if (c >= 0xf0 && c <= 0xf4) {
      more = 3;
      if (c == 0xf0) low = 0x90;
      if (c == 0xf4) high = 0x8f;
    } else return 0;
    if (n < more || p[0] < low || p[0] > high) return 0;
    for (size_t i = 1; i < more; ++i) if ((p[i] & 0xc0) != 0x80) return 0;
    p += more;
    n -= more;
  }
  return 1;
}

static int valid_text(const char *s, size_t cap)
{
  const char *end = s ? memchr(s, 0, cap) : NULL;
  return end && valid_utf8((const unsigned char *)s, (size_t)(end - s));
}

static int valid_key(const RFMediaKey *key, int required)
{
  return key && valid_text(key->scope, sizeof key->scope) && valid_text(key->id, sizeof key->id) &&
      (!!key->scope[0] == !!key->id[0]) && (!required || key->id[0]);
}

static int same_key(const RFMediaKey *a, const RFMediaKey *b)
{
  return !strcmp(a->scope, b->scope) && !strcmp(a->id, b->id);
}

static void encode_be(unsigned char *p, size_t width, uint64_t v)
{
  while (width) { p[--width] = (unsigned char)v; v >>= 8; }
}

static uint64_t number(Codec *c, size_t width, uint64_t value)
{
  if (c->bad || width > c->cap - c->used) { c->bad = 1; return 0; }
  if (c->in) {
    value = 0;
    for (size_t i = 0; i < width; ++i) value = (value << 8) | c->in[c->used + i];
  } else encode_be(c->out + c->used, width, value);
  c->used += width;
  return value;
}

/* Decode a signed two's-complement data value without implementation-defined
 * unsigned-to-signed conversion. */
static int64_t signed_number(Codec *c, int64_t value)
{
  uint64_t u = number(c, 8, (uint64_t)value);
  return u <= INT64_MAX ? (int64_t)u : -1 - (int64_t)(UINT64_MAX - u);
}

static void text_field(Codec *c, char *s, size_t cap)
{
  if (c->bad) return;
  if (!c->in && !valid_text(s, cap)) { c->bad = 1; return; }
  size_t n = (size_t)number(c, 2, c->in ? 0 : strlen(s));
  if (c->bad || n >= cap || n > c->cap - c->used) { c->bad = 1; return; }
  if (c->in) {
    if (!valid_utf8(c->in + c->used, n)) { c->bad = 1; return; }
    memcpy(s, c->in + c->used, n);
    s[n] = 0;
  } else memcpy(c->out + c->used, s, n);
  c->used += n;
}

static int checked(Codec *c, int value, int min, int max)
{
  int64_t v = signed_number(c, value);
  if (v < min || v > max) { c->bad = 1; return 0; }
  return (int)v;
}

#define TEXT(v) text_field(c, (v), sizeof(v))
#define KEY(v) key_field(c, &(v))
#define COPY(v) copy_fields(c, &(v))
#define U64(v) ((v) = number(c, 8, (v)))
#define I64(v) ((v) = signed_number(c, (v)))
#define ENUM(v, min, max) ((v) = checked(c, (v), (min), (max)))

static void key_field(Codec *c, RFMediaKey *key)
{
  TEXT(key->scope);
  TEXT(key->id);
  if (!!key->scope[0] != !!key->id[0]) c->bad = 1;
}

static void copy_fields(Codec *c, RFMediaCopy *p)
{
  KEY(p->item);
  KEY(p->representation);
  TEXT(p->revision);
  TEXT(p->mime);
  U64(p->bytes);
}

static int exact_copy(const RFMediaCopy *copy, const RFMediaKey *item)
{
  return item->id[0] && same_key(&copy->item, item) && copy->representation.id[0] &&
      copy->revision[0] && copy->mime[0] && copy->bytes;
}

static void entry_fields(Codec *c, RFMediaEntry *e)
{
  KEY(e->occurrence);
  KEY(e->label.item);
  KEY(e->label.artwork);
  TEXT(e->label.title);
  TEXT(e->label.channel);
  COPY(e->copy);
  I64(e->duration_ms);
  I64(e->bookmark_ms);
  TEXT(e->viewing_basis);
}

static void row_fields(Codec *c, RFMediaRow *r)
{
  KEY(r->key);
  KEY(r->playlist);
  KEY(r->occurrence);
  KEY(r->job);
  TEXT(r->basis);
  entry_fields(c, &r->entry);
  COPY(r->rec_copy);
  ENUM(r->source, RF_MEDIA_UNKNOWN, RF_MEDIA_UNAVAILABLE);
  ENUM(r->refresh, RF_MEDIA_REFRESH_UNKNOWN, RF_MEDIA_REFRESH_BLOCKED);
  ENUM(r->state, RF_MEDIA_JOB_NONE, RF_MEDIA_JOB_CANCELLED);
  ENUM(r->error, RF_MEDIA_CORRUPT, RF_MEDIA_PENDING);
  U64(r->ordinal);
  U64(r->done_bytes);
  U64(r->total_bytes);
  U64(r->entry_count);
  U64(r->rec_count);
  U64(r->device_count);
  I64(r->activity_ms);
  I64(r->published_ms);
  I64(r->refreshed_ms);
  ENUM(r->viewed, 0, 1);
  ENUM(r->completed, 0, 1);
  ENUM(r->device_playable, 0, 1);
  uint64_t actions = number(c, 8, r->actions);
  if (actions > UINT_MAX) c->bad = 1;
  r->actions = (unsigned)actions;
  /* Older credential-scoped projections remain usable offline. Journals
   * have their own codec and are not affected by this optional suffix. */
  if (c->in && c->used == c->cap) {
    r->eta_seconds = r->next_eligible_ms = -1;
    r->total_known = r->total_bytes != 0;
    return;
  }
  ENUM(r->playlist_kind, RF_MEDIA_PLAYLIST_UNKNOWN, RF_MEDIA_PLAYLIST_ORDINARY);
  ENUM(r->sync_failure, RF_MEDIA_SYNC_NO_FAILURE, RF_MEDIA_SYNC_PAGINATION);
  ENUM(r->job_failure, RF_MEDIA_JOB_NO_FAILURE, RF_MEDIA_JOB_INTERRUPTED);
  ENUM(r->acquisition, RF_MEDIA_JOB_NONE, RF_MEDIA_JOB_CANCELLED);
  I64(r->next_eligible_ms);
  I64(r->eta_seconds);
  ENUM(r->total_known, 0, 1);
}

// @relation(RF-SW-MEDIA-HELM-007, RF-SW-MEDIA-HELM-008, RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-013, RF-SW-MEDIA-HELM-029, scope=range_start, role=Implementation)
static void intent_fields(Codec *c, RFMediaIntent *i)
{
  RFMediaRequest *r = &i->request;
  RFMediaObservation *o = &r->observation;
  TEXT(i->id);
  TEXT(i->order);
  ENUM(r->action, RF_MEDIA_RETIRED_REFRESH, RF_MEDIA_SEND_OBSERVATION);
  KEY(r->key);
  COPY(r->copy);
  ENUM(o->kind, RF_MEDIA_OBS_PLAYED, RF_MEDIA_OBS_COMPLETE);
  KEY(o->item);
  U64(o->play_id);
  U64(o->sequence);
  I64(o->position_ms);
  I64(o->duration_ms);
  I64(o->observed_unix_ms);
  ENUM(o->bookmark, RF_MEDIA_BOOKMARK_KEEP, RF_MEDIA_BOOKMARK_CLEAR);
  TEXT(o->basis);
  TEXT(r->basis);
  ENUM(i->acquisition, RF_MEDIA_JOB_NONE, RF_MEDIA_JOB_CANCELLED);
  ENUM(i->transfer, RF_MEDIA_JOB_NONE, RF_MEDIA_JOB_CANCELLED);
  KEY(i->rec_job);
  COPY(i->source);
  U64(i->offset);
  ENUM(i->error, RF_MEDIA_CORRUPT, RF_MEDIA_PENDING);
  TEXT(i->receipt);
  TEXT(i->wire_play_id);
  U64(i->base_version);
  U64(i->history_epoch);
  ENUM(i->frozen, 0, 1);
  if (!i->id[0] || !i->order[0] || i->offset > i->source.bytes) c->bad = 1;
  if (!c->bad && r->action == RF_MEDIA_DEVICE_DOWNLOAD &&
      ((i->offset || i->transfer == RF_MEDIA_JOB_COMPLETE) && !exact_copy(&i->source, &r->key)))
    c->bad = 1;
  if (r->action == RF_MEDIA_DEVICE_DOWNLOAD && i->transfer == RF_MEDIA_JOB_COMPLETE && i->offset != i->source.bytes)
    c->bad = 1;
  /* Optional suffix: preserve existing durable v1 records and frozen payloads. */
  if (c->in ? c->used < c->cap : i->predecessor[0]) {
    TEXT(i->predecessor);
    if (r->action != RF_MEDIA_SEND_OBSERVATION || o->kind != RF_MEDIA_OBS_PLAYED ||
        strlen(i->predecessor) != 36 || !strcmp(i->predecessor, i->id)) c->bad = 1;
  }
}

#undef TEXT
#undef KEY
#undef COPY
#undef U64
#undef I64
#undef ENUM

/* FNV-1a detects unintended record damage, not malicious disk writers. */
static uint32_t checksum(const unsigned char *data, size_t n)
{
  uint32_t value = UINT32_C(2166136261);
  for (size_t i = 0; i < n; ++i) value = (value ^ data[i]) * UINT32_C(16777619);
  return value;
}

static RFMediaResult decode_intent(const unsigned char *data, size_t len, RFMediaIntent *out)
{
  if (!data || len < 8 || len > PAYLOAD_MAX || memcmp(data, "RFI\1", 4)) return RF_MEDIA_CORRUPT;
  Codec c = {.in = data, .used = 4, .cap = len - 4};
  *out = (RFMediaIntent){0};
  intent_fields(&c, out);
  Codec trailer = {.in = data + len - 4, .cap = 4};
  if (c.bad || c.used != c.cap || number(&trailer, 4, 0) != checksum(data, len - 4))
    return RF_MEDIA_CORRUPT;
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_store_intent_put(RFMediaStore *s, const RFMediaIntent *intent)
{
  if (!s || !intent) return RF_MEDIA_INVALID;
  if (!s->disk) return RF_MEDIA_DENIED;
  unsigned char *bytes = malloc(PAYLOAD_MAX);
  if (!bytes) return RF_MEDIA_NOMEM;
  memcpy(bytes, "RFI\1", 4);
  Codec c = {.out = bytes, .used = 4, .cap = PAYLOAD_MAX};
  RFMediaIntent value = *intent;
  intent_fields(&c, &value);
  number(&c, 4, checksum(bytes, c.used));
  RFMediaResult result = c.bad ? RF_MEDIA_INVALID :
      rf_media_disk_record_put(s->disk, value.id, bytes, c.used);
  free(bytes);
  return result;
}

RFMediaResult rf_media_store_intent_remove(RFMediaStore *s, const char *id)
{
  if (!s || !valid_text(id, RF_MEDIA_ID_CAP) || !*id) return RF_MEDIA_INVALID;
  return s->disk ? rf_media_disk_record_remove(s->disk, id) : RF_MEDIA_DENIED;
}

typedef struct { char *order; unsigned char *bytes; size_t size; } Pending;
typedef struct { Pending *records; size_t len, cap; } PendingList;

static RFMediaResult save_pending(void *ctx, const char *id, const void *data, size_t len)
{
  PendingList *list = ctx;
  RFMediaIntent value;
  RFMediaResult rc = decode_intent(data, len, &value);
  if (rc != RF_MEDIA_OK) return rc;
  if (!valid_text(id, RF_MEDIA_ID_CAP) || strcmp(id, value.id)) return RF_MEDIA_CORRUPT;
  if (list->len == list->cap) {
    if (list->cap > SIZE_MAX / sizeof(Pending) / 2) return RF_MEDIA_NOMEM;
    size_t cap = list->cap ? list->cap * 2 : 16;
    Pending *p = realloc(list->records, cap * sizeof *p);
    if (!p) return RF_MEDIA_NOMEM;
    list->records = p;
    list->cap = cap;
  }
  size_t order_len = strlen(value.order) + 1;
  unsigned char *copy = malloc(len + order_len);
  if (!copy) return RF_MEDIA_NOMEM;
  memcpy(copy, data, len);
  memcpy(copy + len, value.order, order_len);
  list->records[list->len++] = (Pending){.order = (char *)copy + len, .bytes = copy, .size = len};
  return RF_MEDIA_OK;
}

static int compare_pending(const void *left, const void *right)
{
  const Pending *a = left, *b = right;
  return strcmp(a->order, b->order);
}

RFMediaResult rf_media_store_intents(RFMediaStore *s, RFMediaIntentFn fn, void *ctx)
{
  if (!s || !fn) return RF_MEDIA_INVALID;
  if (!s->disk) return RF_MEDIA_DENIED;
  PendingList list = {0};
  RFMediaResult rc = rf_media_disk_records(s->disk, save_pending, &list);
  if (rc == RF_MEDIA_OK && list.len > 1) {
    qsort(list.records, list.len, sizeof *list.records, compare_pending);
    for (size_t i = 1; i < list.len; ++i) {
      if (!strcmp(list.records[i-1].order, list.records[i].order)) { rc = RF_MEDIA_CORRUPT; break; }
    }
  }
  for (size_t i = 0; rc == RF_MEDIA_OK && i < list.len; ++i) {
    RFMediaIntent value;
    rc = decode_intent(list.records[i].bytes, list.records[i].size, &value);
    if (rc == RF_MEDIA_OK) rc = fn(ctx, &value);
  }
  for (size_t i = 0; i < list.len; ++i) free(list.records[i].bytes);
  free(list.records);
  return rc;
}
// @relation(RF-SW-MEDIA-HELM-007, RF-SW-MEDIA-HELM-008, RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-013, RF-SW-MEDIA-HELM-029, scope=range_end)

#define ROWS "media_rows_v1"
#define STAGE "temp.media_stage_v1"
#define CHECKPOINT "media_checkpoint_v1"
#define VIDEO_SEEK "media_video_seek_v1"
#define VIDEO_ITEM "media_video_item_v1"
#define PLAYABLE "media_playable_v1"
#define COLUMNS "(kind INTEGER NOT NULL,scope TEXT NOT NULL,id TEXT NOT NULL," \
  "parent_scope TEXT NOT NULL,parent_id TEXT NOT NULL,item_scope TEXT NOT NULL,item_id TEXT NOT NULL," \
  "seek BLOB NOT NULL,playable INTEGER NOT NULL,payload BLOB NOT NULL,PRIMARY KEY(kind,scope,id))"
#define VALUES " VALUES (?,?,?,?,?,?,?,?,?,?)"

/* Table enum numbers below are also on-disk discriminators. */
_Static_assert(RF_MEDIA_PLAYLISTS == 0 && RF_MEDIA_OCCURRENCES == 1 && RF_MEDIA_ITEMS == 2 &&
    RF_MEDIA_REC_JOBS == 3 && RF_MEDIA_DEVICE_JOBS == 4 && RF_MEDIA_REC_COPIES == 5 &&
    RF_MEDIA_DEVICE_COPIES == 6 && RF_MEDIA_HISTORY == 7 && RF_MEDIA_SYNC == 8, "media table discriminators changed");

static RFMediaResult db_result(int rc)
{
  switch (rc & 255) {
    case SQLITE_OK: case SQLITE_ROW: case SQLITE_DONE: return RF_MEDIA_OK;
    case SQLITE_NOMEM: return RF_MEDIA_NOMEM;
    case SQLITE_BUSY: case SQLITE_LOCKED: return RF_MEDIA_BUSY;
    case SQLITE_FULL: return RF_MEDIA_SPACE;
    case SQLITE_READONLY: case SQLITE_PERM: case SQLITE_AUTH: return RF_MEDIA_DENIED;
    case SQLITE_CORRUPT: case SQLITE_NOTADB: return RF_MEDIA_CORRUPT;
    case SQLITE_CONSTRAINT: return RF_MEDIA_INVALID;
    default: return RF_MEDIA_IO;
  }
}

static int sql(RFMediaStore *s, const char *statement)
{
  return sqlite3_exec(s->db, statement, NULL, NULL, NULL);
}

static int read_int(RFMediaStore *s, const char *query, int *value)
{
  sqlite3_stmt *st=NULL;
  int rc=sqlite3_prepare_v2(s->db,query,-1,&st,NULL);
  if (rc==SQLITE_OK) {
    rc=sqlite3_step(st);
    if (rc==SQLITE_ROW) { *value=sqlite3_column_int(st,0); rc=SQLITE_OK; }
    else if (rc==SQLITE_DONE) rc=SQLITE_ERROR;
  }
  sqlite3_finalize(st);
  return rc;
}

RFMediaResult rf_media_store_open(RFMediaStore **out, RFStore *db, RFMediaDisk *disk)
{
  if (!out || !db || !db->db) return RF_MEDIA_INVALID;
  *out = NULL;
  RFMediaStore *s = calloc(1, sizeof *s);
  if (!s) return RF_MEDIA_NOMEM;
  s->db = db->db;
  s->disk = disk;
  int objects=0;
  /* The render thread borrows an RFStore with the standard write timeout.
   * Do not wait on a lock to attach the reader; the next poll can retry. */
  if (!disk) sqlite3_busy_timeout(s->db,0);
  int rc=read_int(s,"SELECT count(*) FROM sqlite_master WHERE name IN ('" ROWS "','" CHECKPOINT
    "','media_seek_v1','media_job_item_v1')",&objects);
  if (!disk) sqlite3_busy_timeout(s->db,RF_STORE_BUSY_MS);
  if (rc==SQLITE_OK && objects!=4 && disk) {
    rc=sql(s,"BEGIN IMMEDIATE");
    if (rc==SQLITE_OK) {
      rc=sql(s,"CREATE TABLE IF NOT EXISTS " ROWS COLUMNS ";"
               "CREATE INDEX IF NOT EXISTS media_seek_v1 ON " ROWS "(kind,parent_scope,parent_id,seek);"
               "CREATE INDEX IF NOT EXISTS media_job_item_v1 ON " ROWS "(kind,item_scope,item_id,seek);"
               "CREATE TABLE IF NOT EXISTS " CHECKPOINT "(slot INTEGER PRIMARY KEY,token TEXT NOT NULL); COMMIT;");
      if (rc!=SQLITE_OK) (void)sql(s,"ROLLBACK");
    }
  } else if (rc==SQLITE_OK && objects!=4) {
    free(s);
    return RF_MEDIA_MISSING;
  }
  if (rc == SQLITE_OK) *out = s;
  else free(s);
  return db_result(rc);
}

static int catalog_index_count(RFMediaStore *s,int *count)
{
  return read_int(s,"SELECT count(*) FROM sqlite_master WHERE type='index' AND tbl_name='" ROWS
    "' AND name IN ('" VIDEO_SEEK "','" VIDEO_ITEM "','" PLAYABLE "')",count);
}

RFMediaResult rf_media_store_upgrade_indexes(RFMediaStore *s)
{
  if (!s || !s->disk) return RF_MEDIA_DENIED;
  if (!sqlite3_get_autocommit(s->db)) return RF_MEDIA_BUSY;
  int rc=sql(s,"BEGIN");
  if (rc!=SQLITE_OK) return db_result(rc);
  int indexes=0, large=0;
  rc=catalog_index_count(s,&indexes);
  /* Check for a 16,385th row without taking the writer slot. Build from
   * that same snapshot or return BUSY if another writer beat us to it. */
  if (rc==SQLITE_OK && indexes!=3)
    rc=read_int(s,"SELECT EXISTS(SELECT 1 FROM " ROWS " LIMIT 1 OFFSET 16384)",&large);
  if (rc==SQLITE_OK && indexes!=3 && !large)
    rc=sql(s,"CREATE INDEX IF NOT EXISTS " VIDEO_SEEK " ON " ROWS "(parent_scope,parent_id,seek,item_id)"
             " WHERE kind=1 AND item_id<>'';"
             "CREATE INDEX IF NOT EXISTS " VIDEO_ITEM " ON " ROWS "(parent_scope,parent_id,item_scope,item_id)"
             " WHERE kind=1 AND item_id<>'';"
             "CREATE INDEX IF NOT EXISTS " PLAYABLE " ON " ROWS "(scope,id) WHERE kind=6 AND playable=1;");
  if (rc==SQLITE_OK) rc=sql(s,"COMMIT");
  if (rc!=SQLITE_OK && !sqlite3_get_autocommit(s->db)) (void)sql(s,"ROLLBACK");
  return rc==SQLITE_INTERRUPT ? RF_MEDIA_BUSY : db_result(rc);
}

void rf_media_store_close(RFMediaStore *s)
{
  if (!s) return;
  rf_media_store_snapshot_abort(s);
  for (int i=0;i<READ_SHAPES;++i) {
    sqlite3_finalize(s->get[i]);
    sqlite3_finalize(s->page[i]);
  }
  sqlite3_finalize(s->item_job);
  sqlite3_finalize(s->video_count);
  sqlite3_finalize(s->video_window);
  free(s);
}

/* An open reader can outlive a schema upgrade. Use the cheaper query
 * shapes once all supporting indexes are available. None of the read SQL
 * requires an index by name. */
static int catalog_plan(RFMediaStore *s)
{
  int version=0;
  int rc=read_int(s,"PRAGMA schema_version",&version);
  if (rc!=SQLITE_OK || (s->schema_known && version==s->schema_version)) return rc;
  int indexes=0;
  rc=catalog_index_count(s,&indexes);
  if (rc!=SQLITE_OK) return rc;
  int indexed=indexes==3;
  if (s->indexed!=indexed) {
    sqlite3_stmt **plans[]={&s->get[READ_PLAYLIST],&s->page[READ_PLAYLIST],&s->video_count,&s->video_window};
    for (size_t i=0;i<sizeof plans/sizeof *plans;++i) {
      sqlite3_finalize(*plans[i]);
      *plans[i]=NULL;
    }
  }
  s->indexed=indexed;
  s->schema_known=1;
  s->schema_version=version;
  return SQLITE_OK;
}

/* Reuse the query, not its results or read snapshot. Every read resets its
 * cursor and drops borrowed bindings before returning, including on errors. */
static int prepare_read(RFMediaStore *s, sqlite3_stmt **st, const char *query)
{
  return *st ? SQLITE_OK : sqlite3_prepare_v2(s->db, query, -1, st, NULL);
}

static void reset_read(sqlite3_stmt *st)
{
  if (!st) return;
  sqlite3_reset(st);
  sqlite3_clear_bindings(st);
}

static int valid_table(RFMediaTable table)
{
  return table >= RF_MEDIA_PLAYLISTS && table <= RF_MEDIA_SYNC;
}

static int local_table(RFMediaTable table)
{
  return table == RF_MEDIA_DEVICE_COPIES || table == RF_MEDIA_DEVICE_JOBS;
}

/* A prefix-friendly unsigned BLOB makes the keyset seek a single indexed
 * range, including on SQLite versions without row-value comparisons. Invert
 * both ID bytes and terminators for history's descending byte order. */
static size_t seek_key(RFMediaTable table, const RFMediaCursor *cursor, unsigned char out[SEEK_MAX])
{
  uint64_t sort = 0;
  if (table == RF_MEDIA_OCCURRENCES) sort = cursor->ordinal;
  if (table == RF_MEDIA_HISTORY || table == RF_MEDIA_REC_JOBS || table == RF_MEDIA_DEVICE_JOBS)
    sort = ~((uint64_t)cursor->time_ms ^ (UINT64_C(1) << 63));
  encode_be(out, 8, sort);
  size_t scope = strlen(cursor->key.scope) + 1, id = strlen(cursor->key.id) + 1;
  memcpy(out + 8, cursor->key.scope, scope);
  memcpy(out + 8 + scope, cursor->key.id, id);
  size_t len = 8 + scope + id;
  if (table == RF_MEDIA_HISTORY) for (size_t i = 8; i < len; ++i) out[i] ^= 0xff;
  return len;
}

static int bind_key(sqlite3_stmt *st, int index, const RFMediaKey *key)
{
  int rc = sqlite3_bind_text(st, index, key->scope, -1, SQLITE_STATIC);
  return rc == SQLITE_OK ? sqlite3_bind_text(st, index + 1, key->id, -1, SQLITE_STATIC) : rc;
}

/* The arguments used by SQLITE_STATIC remain live until step/reset/finalize. */
static RFMediaResult write_row(sqlite3_stmt *st, const RFMediaChange *change, unsigned char *bytes)
{
  const RFMediaTable table = change->table;
  RFMediaRow r = *change->row;
  Codec c = {.out = bytes, .cap = PAYLOAD_MAX};
  row_fields(&c, &r);
  if (c.bad || !same_key(&r.key, &change->key) ||
      (table == RF_MEDIA_OCCURRENCES && !r.playlist.id[0]) ||
      (table == RF_MEDIA_DEVICE_COPIES && r.device_playable && !exact_copy(&r.entry.copy, &r.key)))
    return RF_MEDIA_INVALID;

  RFMediaCursor cursor = {.ordinal = r.ordinal, .time_ms = r.activity_ms, .key = r.key};
  unsigned char sort[SEEK_MAX];
  size_t len = seek_key(table, &cursor, sort);
  RFMediaKey empty = {0};
  int rc = sqlite3_bind_int(st, 1, table);
  if (rc == SQLITE_OK) rc = bind_key(st, 2, &r.key);
  if (rc == SQLITE_OK) rc = bind_key(st, 4, table == RF_MEDIA_OCCURRENCES ? &r.playlist : &empty);
  if (rc == SQLITE_OK) rc = bind_key(st, 6, &r.entry.label.item);
  if (rc == SQLITE_OK) rc = sqlite3_bind_blob(st, 8, sort, (int)len, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(st, 9, table == RF_MEDIA_DEVICE_COPIES && r.device_playable);
  if (rc == SQLITE_OK) rc = sqlite3_bind_blob(st, 10, bytes, (int)c.used, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  sqlite3_reset(st);
  sqlite3_clear_bindings(st);
  return db_result(rc);
}

static RFMediaResult write_changes(RFMediaStore *s, const RFMediaChange *changes, size_t count, int stage)
{
  if (!count) return RF_MEDIA_OK;
  sqlite3_stmt *upsert = NULL, *remove = NULL;
  unsigned char *bytes = malloc(PAYLOAD_MAX);
  if (!bytes) return RF_MEDIA_NOMEM;
  RFMediaResult result = RF_MEDIA_OK;
  for (size_t i = 0; result == RF_MEDIA_OK && i < count; ++i) {
    const RFMediaChange *change = &changes[i];
    if (!valid_table(change->table) || !valid_key(&change->key, 1) ||
        (stage && (local_table(change->table) || change->remove)) || (!change->remove && !change->row)) {
      result = RF_MEDIA_INVALID;
      break;
    }
    int rc = SQLITE_OK;
    if (change->remove) {
      if (!remove) rc = sqlite3_prepare_v2(s->db, "DELETE FROM " ROWS " WHERE kind=? AND scope=? AND id=?",
                                           -1, &remove, NULL);
      if (rc == SQLITE_OK) rc = sqlite3_bind_int(remove, 1, change->table);
      if (rc == SQLITE_OK) rc = bind_key(remove, 2, &change->key);
      if (rc == SQLITE_OK) rc = sqlite3_step(remove);
      if (remove) {
        sqlite3_reset(remove);
        sqlite3_clear_bindings(remove);
      }
      result = db_result(rc);
    } else {
      if (!upsert) rc = sqlite3_prepare_v2(s->db, stage ? "INSERT INTO " STAGE VALUES :
          "INSERT OR REPLACE INTO " ROWS VALUES, -1, &upsert, NULL);
      result = rc == SQLITE_OK ? write_row(upsert, change, bytes) : db_result(rc);
    }
  }
  sqlite3_finalize(remove);
  sqlite3_finalize(upsert);
  free(bytes);
  return result;
}

static RFMediaResult finish_write(RFMediaStore *s, RFMediaResult result)
{
  if (result == RF_MEDIA_OK) result = db_result(sql(s, "COMMIT"));
  if (result != RF_MEDIA_OK) sql(s, "ROLLBACK");
  return result;
}

static RFMediaResult write_checkpoint(RFMediaStore *s, const char *checkpoint)
{
  sqlite3_stmt *st = NULL;
  int rc = sqlite3_prepare_v2(s->db, "INSERT OR REPLACE INTO " CHECKPOINT " VALUES (1,?)", -1, &st, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_text(st, 1, checkpoint, -1, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  sqlite3_finalize(st);
  return db_result(rc);
}

RFMediaResult rf_media_store_apply(RFMediaStore *s, const RFMediaChange *changes, size_t count,
    const char *checkpoint)
{
  if (!s || (count && !changes) || (checkpoint && !valid_text(checkpoint, RF_MEDIA_ID_CAP))) return RF_MEDIA_INVALID;
  if (!s->disk) return RF_MEDIA_DENIED;
  int rc = sql(s, "BEGIN IMMEDIATE");
  if (rc != SQLITE_OK) return db_result(rc);
  RFMediaResult result = write_changes(s, changes, count, 0);
  if (result == RF_MEDIA_OK && checkpoint) result = write_checkpoint(s, checkpoint);
  return finish_write(s, result);
}

// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-005, RF-SW-MEDIA-HELM-028, scope=range_start, role=Implementation)
RFMediaResult rf_media_store_snapshot_begin(RFMediaStore *s)
{
  if (!s) return RF_MEDIA_INVALID;
  if (!s->disk) return RF_MEDIA_DENIED;
  if (s->staging || !sqlite3_get_autocommit(s->db)) return RF_MEDIA_BUSY;
  /* The normal owner initializes the asset schema before worker startup.
   * Standalone media stores can also bootstrap it on their first sync. */
  if (!s->assets_ready) {
    int exists=0;
    int check=read_int(s,"SELECT count(*) FROM sqlite_master WHERE name='noc_assets'",&exists);
    if (check!=SQLITE_OK) return db_result(check);
    if (!exists) {
      check=rf_assets_upgrade(&(RFStore){.db=s->db});
      if (check!=SQLITE_OK) return db_result(check);
    }
    s->assets_ready=1;
  }
  int rc = sql(s, "CREATE TABLE IF NOT EXISTS " RF_ART_STAGE "(id TEXT PRIMARY KEY) WITHOUT ROWID;"
                   "DELETE FROM " RF_ART_STAGE ";CREATE TABLE " STAGE COLUMNS);
  if (rc == SQLITE_OK) s->staging = 1;
  return db_result(rc);
}

void rf_media_store_snapshot_abort(RFMediaStore *s)
{
  if (s && s->staging && sql(s, "DROP TABLE " STAGE) == SQLITE_OK) s->staging = 0;
}

RFMediaResult rf_media_store_snapshot_stage(RFMediaStore *s, const RFMediaChange *changes, size_t count)
{
  if (!s) return RF_MEDIA_INVALID;
  if (!s->disk) return RF_MEDIA_DENIED;
  if (!s->staging) return RF_MEDIA_INVALID;
  if (!sqlite3_get_autocommit(s->db)) return RF_MEDIA_BUSY;
  RFMediaResult result = count && !changes ? RF_MEDIA_INVALID : write_changes(s, changes, count, 1);
  for (size_t i=0;result==RF_MEDIA_OK && i<count;i++) {
    if (changes[i].table!=RF_MEDIA_ITEMS && changes[i].table!=RF_MEDIA_PLAYLISTS) continue;
    const RFMediaKey *key=&changes[i].row->entry.label.artwork;
    if (!key->id[0]) continue;
    if (strcmp(key->scope,"rec") || strlen(key->id)>=sizeof ((RFAsset *)0)->event) {
      result=RF_MEDIA_INVALID;
      break;
    }
    sqlite3_stmt *insert=NULL;
    int rc=sqlite3_prepare_v2(s->db,"INSERT OR IGNORE INTO " RF_ART_STAGE " VALUES(?)",-1,&insert,NULL);
    if (rc==SQLITE_OK) rc=sqlite3_bind_text(insert,1,key->id,-1,SQLITE_STATIC);
    if (rc==SQLITE_OK) rc=sqlite3_step(insert);
    sqlite3_finalize(insert);
    result=db_result(rc);
  }
  if (result != RF_MEDIA_OK) rf_media_store_snapshot_abort(s);
  return result;
}

static RFMediaResult check_snapshot(RFMediaStore *s)
{
  sqlite3_stmt *st = NULL;
  /* The worker validates the wire walk. Also protect the normalized joins
   * against cross-page omissions (a placeholder intentionally has no item). */
  int rc = sqlite3_prepare_v2(s->db, "SELECT 1 FROM " STAGE " r WHERE"
    " (r.kind=1 AND NOT EXISTS (SELECT 1 FROM " STAGE " p WHERE p.kind=0 AND"
    " p.scope=r.parent_scope AND p.id=r.parent_id)) OR"
    " (r.kind IN (1,3,7) AND r.item_id<>'' AND NOT EXISTS (SELECT 1 FROM " STAGE " i WHERE"
    " i.kind=2 AND i.scope=r.item_scope AND i.id=r.item_id)) OR"
    " (r.kind=5 AND NOT EXISTS (SELECT 1 FROM " STAGE " i WHERE i.kind=2 AND i.scope=r.scope AND i.id=r.id))"
    " LIMIT 1", -1, &st, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  sqlite3_finalize(st);
  return rc == SQLITE_ROW ? RF_MEDIA_INVALID : db_result(rc);
}

RFMediaResult rf_media_store_snapshot_publish(RFMediaStore *s)
{
  if (!s) return RF_MEDIA_INVALID;
  if (!s->disk) return RF_MEDIA_DENIED;
  if (!s->staging) return RF_MEDIA_INVALID;
  if (!sqlite3_get_autocommit(s->db)) return RF_MEDIA_BUSY;
  RFMediaResult result = check_snapshot(s);
  if (result == RF_MEDIA_OK) {
    int rc = sql(s, "BEGIN IMMEDIATE");
    result = db_result(rc);
    if (rc == SQLITE_OK) {
      result = db_result(sql(s, "DELETE FROM " ROWS " WHERE kind NOT IN (4,6);"
          "INSERT INTO " ROWS " SELECT * FROM " STAGE ";DROP TABLE " STAGE));
      if (result==RF_MEDIA_OK) result=db_result(rf_art_publish(s->db));
      result = finish_write(s, result);
      if (result == RF_MEDIA_OK) s->staging = 0;
    }
  }
  if (result != RF_MEDIA_OK) rf_media_store_snapshot_abort(s);
  return result;
}
// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-005, RF-SW-MEDIA-HELM-028, scope=range_end)

static RFMediaResult read_row(sqlite3_stmt *st, int col, RFMediaRow *r)
{
  const unsigned char *data = sqlite3_column_blob(st, col);
  int len = sqlite3_column_bytes(st, col);
  if (!data || len <= 0 || len > PAYLOAD_MAX) return RF_MEDIA_CORRUPT;
  *r = (RFMediaRow){0};
  Codec c = {.in = data, .cap = (size_t)len};
  row_fields(&c, r);
  return c.bad || c.used != c.cap ? RF_MEDIA_CORRUPT : RF_MEDIA_OK;
}

// @relation(RF-SW-MEDIA-HELM-003, RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-011, RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-030, scope=range_start, role=Implementation)
#define LOCAL_JOIN " JOIN " ROWS " d ON d.kind=6 AND d.playable=1 AND "
#define LOCAL_BY_ITEM "d.scope=r.item_scope AND d.id=r.item_id"
/* For a small local library, probe membership by playable item instead of
 * visiting a large remote playlist. For larger local libraries, bound the
 * work by the playlist instead. Both paths count occurrences, not items. */
#define PLAYABLE_PRED "c.kind=6 AND c.playable=1"
#define PLAYLIST_PRED "o.kind=1 AND o.item_id<>'' AND o.parent_scope=r.scope AND o.parent_id=r.id"
#define COPY_MATCH "c.scope=o.item_scope AND c.id=o.item_id"
// @relation(RF-SW-MEDIA-HELM-021, scope=line, role=Implementation)
#define PLAYABLE_COUNT "CASE WHEN EXISTS (SELECT 1 FROM " ROWS " c WHERE " PLAYABLE_PRED \
  " LIMIT 1 OFFSET 127) THEN (SELECT count(*) FROM " ROWS " o CROSS JOIN " ROWS " c WHERE " \
  PLAYLIST_PRED " AND " PLAYABLE_PRED " AND " COPY_MATCH ")" \
  " ELSE (SELECT count(*) FROM " ROWS " c CROSS JOIN " ROWS " o WHERE " \
  PLAYABLE_PRED " AND " PLAYLIST_PRED " AND " COPY_MATCH ") END"
/* Without the partial indexes, scan the playlist once via the legacy seek
 * index and look up copies by primary key. Skip that scan for an empty library. */
#define LEGACY_COUNT "CASE WHEN EXISTS (SELECT 1 FROM " ROWS " c WHERE " PLAYABLE_PRED ")" \
  " THEN (SELECT count(*) FROM " ROWS " o CROSS JOIN " ROWS " c WHERE " \
  PLAYLIST_PRED " AND " PLAYABLE_PRED " AND " COPY_MATCH ") ELSE 0 END"
#define PLAYLIST_QUERY(count,filter) "SELECT r.payload," count " FROM " ROWS " r" filter
#define READ_QUERIES(filter) { \
  [READ_PLAIN]="SELECT r.payload FROM " ROWS " r" filter, \
  [READ_PLAYLIST]=PLAYLIST_QUERY(PLAYABLE_COUNT,filter), \
  [READ_LOCAL]="SELECT r.payload,d.payload FROM " ROWS " r LEFT" LOCAL_JOIN \
    "d.scope=CASE WHEN r.kind=2 THEN r.scope ELSE r.item_scope END AND " \
    "d.id=CASE WHEN r.kind=2 THEN r.id ELSE r.item_id END" filter \
}

static ReadShape read_shape(RFMediaTable table)
{
  if (table==RF_MEDIA_PLAYLISTS) return READ_PLAYLIST;
  if (table==RF_MEDIA_ITEMS || table==RF_MEDIA_OCCURRENCES || table==RF_MEDIA_HISTORY) return READ_LOCAL;
  return READ_PLAIN;
}

static RFMediaResult read_projection(sqlite3_stmt *st, RFMediaTable table, RFMediaRow *out)
{
  RFMediaResult rc = read_row(st, 0, out);
  if (rc != RF_MEDIA_OK) return rc;
  if (table == RF_MEDIA_PLAYLISTS) out->device_count = (uint64_t)sqlite3_column_int64(st, 1);
  if (table != RF_MEDIA_ITEMS && table != RF_MEDIA_OCCURRENCES && table != RF_MEDIA_HISTORY) return rc;
  out->device_playable = 0;
  out->entry.copy = (RFMediaCopy){0};
  if (sqlite3_column_type(st, 1) != SQLITE_NULL) {
    RFMediaRow copy;
    rc = read_row(st, 1, &copy);
    if (rc != RF_MEDIA_OK || !copy.device_playable || !exact_copy(&copy.entry.copy, &copy.key)) return RF_MEDIA_CORRUPT;
    out->device_playable = 1;
    out->entry.copy = copy.entry.copy;
  }
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_store_get(RFMediaStore *s, RFMediaTable table, const RFMediaKey *key, RFMediaRow *out)
{
  if (!s || !out || !valid_table(table) || !valid_key(key, 1)) return RF_MEDIA_INVALID;
#define GET_FILTER " WHERE r.kind=? AND r.scope=? AND r.id=?"
  static const char *const queries[READ_SHAPES]=READ_QUERIES(GET_FILTER);
  ReadShape shape=read_shape(table);
  int rc=shape==READ_PLAYLIST ? catalog_plan(s) : SQLITE_OK;
  if (rc==SQLITE_OK) rc=prepare_read(s,&s->get[shape],shape==READ_PLAYLIST && !s->indexed ?
    PLAYLIST_QUERY(LEGACY_COUNT,GET_FILTER) : queries[shape]);
#undef GET_FILTER
  sqlite3_stmt *st=s->get[shape];
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(st, 1, table);
  if (rc == SQLITE_OK) rc = bind_key(st, 2, key);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  RFMediaResult result = rc == SQLITE_ROW ? read_projection(st, table, out) :
      rc == SQLITE_DONE ? RF_MEDIA_MISSING : db_result(rc);
  reset_read(st);
  return result;
}

RFMediaResult rf_media_store_page(RFMediaStore *s, const RFMediaQuery *q, const RFMediaCursor *after,
    RFMediaRow *rows, size_t cap, size_t *count, RFMediaCursor *next)
{
  _Static_assert(SIZE_MAX / sizeof(RFMediaRow) <= INT64_MAX, "page size must fit SQLite LIMIT");
  if (!s || !q || !count || !next || (cap && !rows) || cap > SIZE_MAX / sizeof *rows ||
      !valid_table(q->table) || !valid_key(&q->parent, q->table == RF_MEDIA_OCCURRENCES) ||
      (q->table != RF_MEDIA_OCCURRENCES && q->parent.id[0]) || (after && !valid_key(&after->key, 1)))
    return RF_MEDIA_INVALID;
  *count = 0;
  unsigned char seek[SEEK_MAX];
  size_t len = after ? seek_key(q->table, after, seek) : 0;
#define PAGE_FILTER " WHERE r.kind=? AND r.parent_scope=? AND r.parent_id=? AND r.seek>? ORDER BY r.seek LIMIT ?"
  static const char *const queries[READ_SHAPES]=READ_QUERIES(PAGE_FILTER);
  ReadShape shape=read_shape(q->table);
  int rc=shape==READ_PLAYLIST ? catalog_plan(s) : SQLITE_OK;
  if (rc==SQLITE_OK) rc=prepare_read(s,&s->page[shape],shape==READ_PLAYLIST && !s->indexed ?
    PLAYLIST_QUERY(LEGACY_COUNT,PAGE_FILTER) : queries[shape]);
#undef PAGE_FILTER
  sqlite3_stmt *st=s->page[shape];
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(st, 1, q->table);
  if (rc == SQLITE_OK) rc = bind_key(st, 2, &q->parent);
  if (rc == SQLITE_OK) rc = sqlite3_bind_blob(st, 4, seek, (int)len, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(st, 5, (sqlite3_int64)cap);
  RFMediaResult result = db_result(rc);
  size_t n = 0;
  if (rc == SQLITE_OK) {
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
      result = read_projection(st, q->table, &rows[n]);
      if (result != RF_MEDIA_OK) break;
      ++n;
    }
    if (result == RF_MEDIA_OK) result = db_result(rc);
  }
  reset_read(st);
  if (result == RF_MEDIA_OK) {
    *count = n;
    if (n) *next = (RFMediaCursor){.ordinal = rows[n-1].ordinal, .time_ms = rows[n-1].activity_ms, .key = rows[n-1].key};
  }
  return result;
}
// @relation(RF-SW-MEDIA-HELM-003, RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-011, RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-030, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-011, scope=range_start, role=Implementation)
RFMediaResult rf_media_store_item_job(RFMediaStore *s,RFMediaTable table,const RFMediaKey *item,int active_only,RFMediaRow *out)
{
  if (!s || !out || !valid_key(item,1) ||
      (table!=RF_MEDIA_REC_JOBS && (table!=RF_MEDIA_DEVICE_JOBS || active_only))) return RF_MEDIA_INVALID;
  int rc=prepare_read(s,&s->item_job,"SELECT payload FROM " ROWS
    " WHERE kind=? AND item_scope=? AND item_id=? ORDER BY seek");
  sqlite3_stmt *st=s->item_job;
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(st,1,table);
  if (rc==SQLITE_OK) rc=bind_key(st,2,item);
  RFMediaResult result=db_result(rc);
  if (rc==SQLITE_OK) {
    do {
      rc=sqlite3_step(st);
      if (rc!=SQLITE_ROW) { result=rc==SQLITE_DONE ? RF_MEDIA_MISSING : db_result(rc); break; }
      result=read_row(st,0,out);
    } while (result==RF_MEDIA_OK && active_only && out->state!=RF_MEDIA_JOB_QUEUED &&
      out->state!=RF_MEDIA_JOB_ACQUIRING && out->state!=RF_MEDIA_JOB_PROCESSING && out->state!=RF_MEDIA_JOB_PAUSED);
  }
  reset_read(st);
  return result;
}
// @relation(RF-SW-MEDIA-HELM-004, RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-011, scope=range_end)

/* Rank only actual videos, not unavailable membership placeholders. Keep
 * OFFSET on rowids in the membership index, so only the selected rows reach
 * the payload and job joins. */
#define VIDEO_MEMBERS " FROM " ROWS " WHERE kind=1 AND item_id<>'' AND parent_scope=? AND parent_id=?"
/* seek already includes the complete occurrence key. The redundant tie
 * breaker favors the covering video index over the older seek index, which
 * has to visit the payload table to check item_id for every occurrence. */
#define VIDEO_COVERING_ORDER "seek,item_id"
/* One row per validated local item. Playlist membership is neither required
 * nor counted; an item may occur more than once across multiple lists. */
int rf_media_store_playable_count(RFMediaStore *s)
{
  int count=0;
  return s && read_int(s,"SELECT count(*) FROM " ROWS " WHERE kind=6 AND playable=1",&count)==SQLITE_OK ? count : 0;
}

RFMediaResult rf_media_store_video_count(RFMediaStore *s,const RFMediaKey *playlist,int *total)
{
  if (!s || !valid_key(playlist,1) || !total) return RF_MEDIA_INVALID;
  *total=0;
  int rc=catalog_plan(s);
  if (rc==SQLITE_OK) rc=prepare_read(s,&s->video_count,s->indexed ?
    "SELECT count(*) FROM (SELECT 1" VIDEO_MEMBERS " ORDER BY " VIDEO_COVERING_ORDER ")" :
    "SELECT count(*)" VIDEO_MEMBERS);
  sqlite3_stmt *st=s->video_count;
  if (rc==SQLITE_OK) rc=bind_key(st,1,playlist);
  if (rc==SQLITE_OK) rc=sqlite3_step(st);
  if (rc==SQLITE_ROW) {
    sqlite3_int64 n=sqlite3_column_int64(st,0);
    if (n>INT_MAX) rc=SQLITE_TOOBIG;
    else *total=(int)n;
  }
  reset_read(st);
  return db_result(rc);
}

static RFVideoJob video_job(const RFMediaRow *row)
{
  return (RFVideoJob){.key=row->key,.state=row->state,.failure=row->job_failure,.error=row->error,
    .actions=row->actions,.done=row->done_bytes,.total=row->total_bytes,.updated=row->activity_ms};
}

RFMediaResult rf_media_store_video_window(RFMediaStore *s,const RFMediaKey *playlist,const RFMediaCursor *anchor,
    int skip,RFMediaVideo *videos,int capacity,int *loaded)
{
  if (!s || !valid_key(playlist,1) || (anchor && !valid_key(&anchor->key,1)) ||
      skip<0 || !videos || capacity<=0 || !loaded) return RF_MEDIA_INVALID;
  *loaded=0;
  unsigned char seek[SEEK_MAX];
  size_t len=anchor ? seek_key(RF_MEDIA_OCCURRENCES,anchor,seek) : 0;
#define LATEST_JOB(kind_id) "(SELECT payload FROM " ROWS " WHERE kind=" kind_id \
  " AND item_scope=r.item_scope AND item_id=r.item_id ORDER BY seek LIMIT 1)"
#define VIDEO_WINDOW_QUERY(order) \
    "SELECT r.payload,d.payload,i.payload," LATEST_JOB("4") "," LATEST_JOB("3") \
    " FROM (SELECT rowid,seek" VIDEO_MEMBERS " AND seek>=? ORDER BY " order " LIMIT ? OFFSET ?) w" \
    " CROSS JOIN " ROWS " r ON r.rowid=w.rowid" \
    " LEFT" LOCAL_JOIN LOCAL_BY_ITEM \
    " LEFT JOIN " ROWS " i ON i.kind=2 AND i.scope=r.item_scope AND i.id=r.item_id ORDER BY w.seek"
  int rc=catalog_plan(s);
  if (rc==SQLITE_OK) rc=prepare_read(s,&s->video_window,s->indexed ?
    VIDEO_WINDOW_QUERY(VIDEO_COVERING_ORDER) : VIDEO_WINDOW_QUERY("seek"));
#undef VIDEO_WINDOW_QUERY
#undef LATEST_JOB
  sqlite3_stmt *st=s->video_window;
  if (rc==SQLITE_OK) rc=bind_key(st,1,playlist);
  if (rc==SQLITE_OK) rc=sqlite3_bind_blob(st,3,seek,(int)len,SQLITE_STATIC);
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(st,4,capacity);
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(st,5,skip);
  RFMediaResult result=db_result(rc);
  int n=0;
  while (result==RF_MEDIA_OK && (rc=sqlite3_step(st))==SQLITE_ROW) {
    RFMediaRow row;
    result=read_projection(st,RF_MEDIA_OCCURRENCES,&row);
    if (result!=RF_MEDIA_OK) break;
    RFMediaVideo *v=&videos[n++];
    *v=(RFMediaVideo){.occurrence=row.key,.ordinal=row.ordinal,.label=row.entry.label,
      .playable=row.device_playable,.duration_ms=-1};
    if (sqlite3_column_type(st,2)!=SQLITE_NULL) {
      result=read_row(st,2,&row);
      if (result!=RF_MEDIA_OK) break;
      if (!v->label.title[0]) strcpy(v->label.title,row.entry.label.title);
      strcpy(v->label.channel,row.entry.label.channel);
      v->label.artwork=row.entry.label.artwork;
      v->duration_ms=row.entry.duration_ms;
      v->actions=row.actions;
      v->on_rec=!!row.rec_copy.revision[0];
    }
    for (int col=3;col<=4;col++) {
      if (sqlite3_column_type(st,col)==SQLITE_NULL) continue;
      result=read_row(st,col,&row);
      if (result!=RF_MEDIA_OK) break;
      if (col==3) v->device=video_job(&row);
      else v->rec=video_job(&row);
    }
  }
  if (result==RF_MEDIA_OK) result=db_result(rc);
  reset_read(st);
  if (result==RF_MEDIA_OK) *loaded=n;
  return result;
}
#undef VIDEO_MEMBERS
#undef VIDEO_COVERING_ORDER

// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-021, RF-SW-MEDIA-HELM-028, scope=range_start, role=Implementation)
RFMediaResult rf_media_store_queue(RFMediaStore *s, const RFMediaKey *playlist, RFMediaEntry **out, size_t *count)
{
  if (!s || !valid_key(playlist, 1) || !out || !count) return RF_MEDIA_INVALID;
  *out = NULL;
  *count = 0;
  sqlite3_stmt *st = NULL;
  int rc = sqlite3_prepare_v2(s->db,
      "SELECT r.payload,d.payload,i.payload FROM " ROWS " r" LOCAL_JOIN LOCAL_BY_ITEM
      " LEFT JOIN " ROWS " i ON i.kind=2 AND i.scope=r.item_scope AND i.id=r.item_id"
      " WHERE r.kind=1 AND r.parent_scope=? AND r.parent_id=? ORDER BY r.seek", -1, &st, NULL);
  if (rc == SQLITE_OK) rc = bind_key(st, 1, playlist);
  RFMediaResult result = db_result(rc);
  RFMediaEntry *entries = NULL;
  size_t n = 0, cap = 0;
  if (rc == SQLITE_OK) {
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
      if (n == cap) {
        if (cap > SIZE_MAX / sizeof *entries / 2) { result = RF_MEDIA_NOMEM; break; }
        cap = cap ? cap * 2 : 8;
        RFMediaEntry *grown = realloc(entries, cap * sizeof *entries);
        if (!grown) { result = RF_MEDIA_NOMEM; break; }
        entries = grown;
      }
      RFMediaRow row;
      result = read_row(st, 0, &row);
      if (result != RF_MEDIA_OK) break;
      RFMediaKey occurrence = row.key;
      RFMediaEntry *entry = &entries[n];
      *entry = row.entry;
      if (sqlite3_column_type(st, 2) != SQLITE_NULL) {
        result = read_row(st, 2, &row);
        if (result != RF_MEDIA_OK) break;
        *entry = row.entry;
      } else {
        entry->bookmark_ms = -1;
        entry->viewing_basis[0] = 0;
      }
      result = read_row(st, 1, &row);
      if (result != RF_MEDIA_OK || !row.device_playable || !exact_copy(&row.entry.copy, &row.key)) {
        result = RF_MEDIA_CORRUPT;
        break;
      }
      entry->occurrence = occurrence;
      entry->label.item = row.entry.copy.item;
      entry->copy = row.entry.copy;
      ++n;
    }
    if (result == RF_MEDIA_OK) result = db_result(rc);
  }
  sqlite3_finalize(st);
  if (result != RF_MEDIA_OK || !n) {
    free(entries);
    return result == RF_MEDIA_OK ? RF_MEDIA_EMPTY : result;
  }
  *out = entries;
  *count = n;
  return RF_MEDIA_OK;
}

void rf_media_store_queue_free(RFMediaEntry *entries) { free(entries); }
// @relation(RF-SW-MEDIA-HELM-014, RF-SW-MEDIA-HELM-021, RF-SW-MEDIA-HELM-028, scope=range_end)
