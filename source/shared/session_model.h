#ifndef RF_SESSION_MODEL_H
#define RF_SESSION_MODEL_H

#include "store.h"

typedef enum { RF_SCOPE_MANAGED, RF_SCOPE_PI, RF_SCOPE_ALL } RFSessionScope;
typedef enum { RF_SORT_NEWEST, RF_SORT_OLDEST } RFSessionSort;

typedef struct {
  RFSessionScope scope;
  RFSessionSort sort;
  int unread;
  const char *search; /* NULL or empty disables filtering */
  const char *expanded; /* NULL for root-only results, otherwise disclosed run key */
} RFSessionQuery;

typedef struct {
  char key[RF_OPERATION_SIZE];
  char title[RF_TITLE_SIZE];
  char status[RF_SMALL_SIZE];
  char agent[RF_SMALL_SIZE];
  char goal[RF_TITLE_SIZE], preview[RF_TITLE_SIZE], participant[RF_SMALL_SIZE];
  char session_key[RF_ID_SIZE];
  int managed, disclosure, child;
  int cancel;
  int unread;
  int has_session;
  int has_request;
  int64_t created_ms; /* Goal receipt or first Pi activity; zero if unknown. */
  int64_t updated;
} RFUnit;

typedef struct {
  int unit;
  char participant[RF_SMALL_SIZE], agent[RF_SMALL_SIZE];
  char key[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
  char status[RF_SMALL_SIZE];
  int unread;
  int depth;
  int64_t modified;
} RFUnitChild;

typedef struct {
  RFUnit *units;
  size_t count;
  RFUnitChild *children;
  size_t children_count;
  const RFRequest **requests;
  RFRequest *owned_requests;
} RFSessionModel;

/* Zero-initialize before first build; clear before disposal. Direct builds
 * borrow requests. Store refresh owns a consistent snapshot of request rows. */
void rf_session_clear(RFSessionModel *model);
int rf_session_refresh(RFStore *store, const RFSessionQuery *query, RFSessionModel *model);
int rf_session_build(const RFSession *sessions, size_t ns,
                     const RFRequest *requests, size_t nr,
                     const RFSessionQuery *q, RFSessionModel *model);
/* The durable request a unit acts on, for cancellable/wrap-up checks. */
const RFRequest *rf_session_request(const RFSessionModel *model, size_t unit);
/* Virtualized window over a unit's (already filtered) children. */
int rf_session_children_at(const RFSessionModel *model, size_t unit, long offset,
                           RFUnitChild *rows, size_t limit, size_t *count);
/* Run action eligibility mirroring the NOC web gates. */
int rf_session_cancellable(const RFRequest *request);
int rf_session_wrapup(const RFRequest *request);
int rf_session_cancellable_status(const char *status, int cancel);
int rf_session_wrapup_status(const char *status);

#endif