#ifndef RF_STATISTICS_H
#define RF_STATISTICS_H
#include <stdint.h>
#include <stdlib.h>

/* FLOOR emits at most twenty intervals, independent of the number of events.
 * The variable rows belong to exactly one worker report or pane at a time. */
#define RF_BUCKETS 20
typedef struct { int responses, calls, errors, compactions, spawns, returns; } RFBucket;
typedef struct { int64_t start, end; char title[96]; } RFSpan;
typedef struct { char name[96]; int64_t calls, errors; } RFToolCount;
typedef struct { char name[128], provider[72]; double tokens[6], cost; } RFModelCount;
typedef struct {
  char id[65], title[192], key[65], kind[64];
  double tokens, cost, rank;
  int64_t start, duration, calls, errors;
  int badge;
} RFAgentCount;
typedef struct {
  int64_t records, responses;
  int partial[6], cost_partial, provider_costs, cost_records;
  int64_t first, duration, width, calls, errors, priced, prices;
  double tokens[6], cost, baseline, read, input, assistant, other;
  char fetched[48], proxies[160];
  int stale, buckets, spans, tools, models, compactions, unreadable, peak, returned;
  RFBucket activity[RF_BUCKETS];
  RFSpan *delegation;
  RFToolCount *tool;
  RFModelCount *model;
} RFSummary;
typedef struct {
  RFSummary scope[2];
  int combined, agents, missing;
  RFAgentCount *agent;
} RFStatistics;
static inline void rf_statistics_clear(RFStatistics *s)
{
  for (int i=0;i<2;i++) {
    free(s->scope[i].delegation);
    free(s->scope[i].tool);
    free(s->scope[i].model);
  }
  free(s->agent);
  *s=(RFStatistics){0};
}
#endif
