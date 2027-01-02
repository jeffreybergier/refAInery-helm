#ifndef RF_SESSION_CATALOG_H
#define RF_SESSION_CATALOG_H

#include "store.h"
#include <limits.h>

/* Private store/model projection. Strings are views, backed either by the
 * caller's full rows or by the catalog arena; never by a SQLite statement. */
typedef struct {
  const char *key, *title, *cwd, *goal, *prompt, *answer;
  const char *m_status, *m_kind, *m_agent, *m_run, *m_request;
  const char *j_status, *j_root, *j_received, *d_first;
  int64_t modified;
  int unread, is_root, depth, has_entries;
  int64_t deadline;
} RFCatalogSession;

typedef struct {
  const char *id, *status, *received, *run, *goal, *root;
  int cancel;
} RFCatalogRequest;

typedef struct {
  RFCatalogSession *sessions;
  RFCatalogRequest *requests;
  size_t ns, nr;
  struct RFCatalogChunk *arena;
} RFSessionCatalog;

static inline int rf_catalog_size_ok(uint64_t ns, uint64_t nr)
{
  return nr <= INT_MAX && ns <= (INT_MAX - nr) / 2 &&
         ns <= SIZE_MAX / sizeof(RFCatalogSession) && nr <= SIZE_MAX / sizeof(RFCatalogRequest);
}

/* Ordered exactly like the full store readers, from one read snapshot. */
int rf_store_session_catalog(RFStore *store, int searching, int request_details,
                             RFSessionCatalog *catalog);
void rf_store_session_catalog_clear(RFSessionCatalog *catalog);

#endif
