#ifndef RF_SCREEN_ROWS_H
#define RF_SCREEN_ROWS_H

#include "session_model.h"
#include "viewport.h"
#include <string.h>

/* 900 logical pixels, at least 60 pixels per row, plus clipped edges. */
#define RF_FROZEN_ROWS 18
#define RF_PENDING_ROWS 8

typedef enum { RF_ROWS_NONE, RF_ROWS_THREADS, RF_ROWS_ENTRIES, RF_ROWS_SESSIONS } RFRowKind;

/* A draw only borrows a prepared slice. Entries are cached newest-first;
 * display order is oldest-first followed by the pending outbox. */
typedef struct {
  RFRowKind kind;
  int first, n;
  const RFThread *threads;
  const RFEntry *entries;
  const RFUnit *units;
  const RFSend *pending;
  size_t pending_n;
} RFRowSource;

typedef struct {
  union {
    RFThread threads[RF_FROZEN_ROWS];
    RFEntry entries[RF_FROZEN_ROWS];
    RFUnit units[RF_FROZEN_ROWS];
  } data;
  RFSend pending[RF_PENDING_ROWS];
} RFFrozenRows;

static inline RFRange rf_rows_span(RFRowKind kind, size_t count, RFRange visible)
{
  size_t first = visible.first < count ? visible.first : count;
  size_t end = visible.end < count ? visible.end : count;
  return kind == RF_ROWS_ENTRIES ? (RFRange){ count - end, count - first }
                                 : (RFRange){ first, end };
}

static inline int rf_rows_slot(RFRowSource source, long position)
{
  return position >= source.first && position - source.first < source.n
    ? (int)(position - source.first) : -1;
}

/* Copy only cached visible rows. No fetch, heap ownership, or alias to the
 * live cache remains in the result after the navigation mutates it. */
static inline RFRowSource rf_rows_freeze(RFFrozenRows *dst, RFRowSource src, RFRange span)
{
  RFRowSource out = { .kind = src.kind };
  if (src.n > 0 && src.first >= 0) {
    size_t base = (size_t)src.first;
    size_t first = span.first > base ? span.first : base;
    size_t end = span.end < base + (size_t)src.n ? span.end : base + (size_t)src.n;
    if (end > first) {
      size_t n = end - first;
      if (n > RF_FROZEN_ROWS) n = RF_FROZEN_ROWS;
      out.first = (int)first;
      out.n = (int)n;
      size_t skip = first - base;
      switch (src.kind) {
        case RF_ROWS_THREADS:
          memcpy(dst->data.threads, src.threads + skip, n * sizeof *src.threads);
          out.threads = dst->data.threads;
          break;
        case RF_ROWS_ENTRIES:
          memcpy(dst->data.entries, src.entries + skip, n * sizeof *src.entries);
          out.entries = dst->data.entries;
          break;
        case RF_ROWS_SESSIONS:
          memcpy(dst->data.units, src.units + skip, n * sizeof *src.units);
          out.units = dst->data.units;
          break;
        default: out.n = 0; break;
      }
    }
  }
  if (src.pending_n) {
    out.pending_n = src.pending_n < RF_PENDING_ROWS ? src.pending_n : RF_PENDING_ROWS;
    memcpy(dst->pending, src.pending, out.pending_n * sizeof *src.pending);
    out.pending = dst->pending;
  }
  return out;
}
#endif
