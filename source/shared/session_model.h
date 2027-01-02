#ifndef RF_SESSION_MODEL_H
#define RF_SESSION_MODEL_H

#include "store.h"

typedef enum { RF_SCOPE_MANAGED, RF_SCOPE_PI, RF_SCOPE_ALL, RF_SCOPE_PROGRESS, RF_SCOPE_MENU } RFSessionScope;
typedef enum { RF_SORT_NEWEST, RF_SORT_OLDEST } RFSessionSort;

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
  char preview[RF_TITLE_SIZE], participant[RF_SMALL_SIZE];
  char session_key[RF_ID_SIZE];
  char read_key[65]; /* Managed group representative, not a command target. */
  char request_id[RF_OPERATION_SIZE], run_id[RF_OPERATION_SIZE];
  int managed;
  int unread;
  int has_session;
  int has_entries;
  int has_request;
  int can_cancel; /* Snapshot of root eligibility for the list; recheck at dispatch. */
  int64_t created_ms; /* Goal receipt or first Pi activity; zero if unknown. */
  int64_t updated, deadline;
} RFUnit;

typedef struct {
  int unit;
  char participant[RF_SMALL_SIZE], agent[RF_SMALL_SIZE], status[RF_SMALL_SIZE];
  char key[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
  int depth;
  int roster_index; /* Visible slot -> unfiltered member in this roster. */
} RFUnitChild;
int rf_session_contains(const char *text,const char *query);

typedef struct {
  RFUnit *units;
  size_t count;
  RFUnitChild *children;
  size_t children_count;
  int badges[RF_SCOPE_MENU]; /* Counts-only menu projection, indexed by scope. */
} RFSessionModel;

/* Zero-initialize before first build; clear before disposal. Units and
 * their contiguous participant rows own all displayed values. */
void rf_session_clear(RFSessionModel *model);
/* Read errors leave the previous model intact. Only fields projected for
 * this query are validated; full metadata remains the store readers' job. */
int rf_session_refresh(RFStore *store, const RFSessionQuery *query, RFSessionModel *model);
/* Field arrays used by the query must be NUL-terminated. */
int rf_session_build(const RFSession *sessions, size_t ns,
                     const RFRequest *requests, size_t nr,
                     const RFSessionQuery *q, RFSessionModel *model);
/* Run action eligibility mirroring the NOC web gates. */
int rf_session_cancellable(const RFRequest *request);
int rf_session_wrapup(const RFRequest *request);

#endif