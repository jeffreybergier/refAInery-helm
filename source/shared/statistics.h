#ifndef RF_STATISTICS_H
#define RF_STATISTICS_H
#include <stdint.h>

/* Fixed worker → UI snapshot. No JSON lifetime or allocation on the render path. */
#define RF_BUCKETS 20
#define RF_SPANS 32
#define RF_BREAKDOWN 48
#define RF_AGENTS 32

typedef struct { int responses, calls, errors, compactions, spawns, returns; } RFBucket;
typedef struct { int64_t start, end; char title[72]; } RFSpan;
typedef struct {
  int records, responses, calls, partial[4], cost_partial;
  int64_t first, duration, width;
  double tokens[4], cost;
  int buckets, spans, rows, truncated;
  RFBucket activity[RF_BUCKETS];
  RFSpan delegation[RF_SPANS];
  char breakdown[RF_BREAKDOWN][96];
} RFSummary;
typedef struct {
  RFSummary scope[2];
  int combined, agents, missing, truncated;
  struct { char id[65], title[72], key[65]; double tokens; int depth; } agent[RF_AGENTS];
} RFStatistics;
#endif
