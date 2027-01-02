#ifndef RF_FLOOR_OPERATOR_H
#define RF_FLOOR_OPERATOR_H
#include "store.h"
#include <string.h>

/* List eligibility and dispatch share the server's cancellable request states. */
static inline int rf_floor_cancel_status(const char *status)
{
  return status && (!strcmp(status,"running") || !strcmp(status,"queued") || !strcmp(status,"starting"));
}

typedef struct {
  int tip,hide_errors,usage,steer,wrap,cancel,reply,prompt;
  int retention,keep,removed;
  char status[RF_SMALL_SIZE];
  int64_t deadline;
  char request[RF_OPERATION_SIZE],agent[RF_SMALL_SIZE],title[RF_TITLE_SIZE];
} RFFloorAccess;
/* A session and a request are different authorities. A child retains the
 * request address for steering but never inherits job-wide permissions. */
RFFloorAccess rf_floor_access(RFStore *,const char *selection);

/* Section IDs are persisted in floor_lines. Leave retired ID 4 unused. */
enum { FLOOR_INFO=1, FLOOR_LIVE, FLOOR_RUN, FLOOR_USAGE=5,
       FLOOR_COMBINED, FLOOR_RESPONSES, FLOOR_BRANCHES, FLOOR_DELEGATES };
enum { FLOOR_OPEN_AGENT=1,FLOOR_PIN,FLOOR_PAGE };
#define FLOOR_WINDOW 48
typedef struct {
  char title[192],detail[512],key[RF_SMALL_SIZE];
  int action,value;
} RFFloorLine;
typedef struct {
  int section,first,count,total,offset,pending,failed;
  RFFloorLine rows[FLOOR_WINDOW];
} RFFloorPanel;
void rf_floor_lines(RFStore *,const char *owner,RFFloorPanel *);
#endif
