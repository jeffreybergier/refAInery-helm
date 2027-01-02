#ifndef RF_FLOOR_OPERATOR_H
#define RF_FLOOR_OPERATOR_H
#include "store.h"
#include <string.h>

/* FLOOR supplies the scheduler-aware label. Normalize older agent rows here,
 * never request outcomes. Old peers cannot distinguish recovery from execution. */
static inline const char *rf_floor_agent_status(const char *status)
{
  if (!status) return "";
  if (!strcmp(status,"staged") || !strcmp(status,"ready")) return "queued";
  if (!strcmp(status,"skipped")) return "cancelled";
  if (!strcmp(status,"complete")) return "completed";
  return status;
}

/* List eligibility and dispatch share the server's cancellable request states. */
static inline int rf_floor_cancel_status(const char *status)
{
  return status && (!strcmp(status,"running") || !strcmp(status,"queued") || !strcmp(status,"starting"));
}

typedef struct {
  int tip,hide_errors,usage,steer,wrap,cancel,reply,prompt,root,goal_unread;
  int retention,keep,removed;
  char status[RF_SMALL_SIZE];
  int64_t deadline;
  char request[RF_OPERATION_SIZE],agent[RF_SMALL_SIZE],title[RF_TITLE_SIZE],parent[RF_SMALL_SIZE];
} RFFloorAccess;
/* A session and a request are different authorities. A child retains the
 * request address for steering but never inherits job-wide permissions. */
RFFloorAccess rf_floor_access(RFStore *,const char *selection);
typedef struct { int tier,newest,errors; } RFFloorPreferences;
RFFloorPreferences rf_floor_preferences(RFStore *,const char *key);
/* Zero tier or negative flags leave that preference unchanged. */
int rf_floor_save_preferences(RFStore *,const char *key,int tier,int newest,int errors);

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
