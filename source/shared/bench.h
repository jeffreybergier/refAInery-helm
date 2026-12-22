#ifndef RF_BENCH_H
#define RF_BENCH_H

#ifdef RF_BENCHMARK
#include <SDL.h>

/* Diagnostics only. Buffer samples in memory so logging cannot pace a frame. */
#define RF_BENCH_STEPS 280
#define RF_BENCH_SAMPLES 1024

typedef struct {
  Uint64 cpu, interval, input, sql;
  unsigned fetches, misses, step;
} RFBenchSample;

typedef struct {
  unsigned step, n, idle_draws, fetches, misses;
  Uint32 due;
  Uint64 started, last_present, input, sql;
  RFBenchSample samples[RF_BENCH_SAMPLES];
} RFBench;
#endif
#endif
