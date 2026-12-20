#ifndef RF_SESSION_MODEL_H
#define RF_SESSION_MODEL_H

#include "store.h"

/* Bounded so a revision rebuild never grows with unbounded input; the NOC
 * session projection is small enough that these caps are headroom. */
#define RF_MODEL_UNITS 256
#define RF_MODEL_CHILDREN 1024

typedef enum { RF_SCOPE_MANAGED, RF_SCOPE_PI } RFSessionScope;
typedef enum { RF_SORT_SUBMITTED, RF_SORT_UPDATED, RF_SORT_UPDATED_ASC } RFSessionSort;

typedef struct {
  RFSessionScope scope;
  RFSessionSort sort;
  int unread;
  const char *search; /* NULL or empty disables filtering */
} RFSessionQuery;

typedef struct {
  char key[RF_OPERATION_SIZE];
  char title[RF_TITLE_SIZE];
  char status[RF_SMALL_SIZE];
  char agent[RF_SMALL_SIZE];
  char goal[RF_TITLE_SIZE];
  char session_key[RF_ID_SIZE];
  int managed;
  int cancel;
  int unread;
  int has_session;
  int has_request;
  int64_t submitted;
  int64_t updated;
} RFUnit;

typedef struct {
  int unit;
  char key[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
  char status[RF_SMALL_SIZE];
  int unread;
  int depth;
  int64_t modified;
} RFUnitChild;

typedef struct {
  RFUnit units[RF_MODEL_UNITS];
  size_t count;
  RFUnitChild children[RF_MODEL_CHILDREN];
  size_t children_count;
  const RFRequest *requests[RF_MODEL_UNITS];
} RFSessionModel;

/* Group sessions and requests into run units, apply scope/search/unread
 * filters and the requested ordering. Pure over caller buffers; returns
 * SQLITE_TOOBIG when input exceeds the caps. Rebuild on revision commit
 * only, never per frame. */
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