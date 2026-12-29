/* HELMbench never builds a connected profile. Expose the BUNK room to the
 * synthetic committed replica, exactly when there is no NOC worker. This
 * adapter affects only UI calls in the benchmark main translation unit. */
static int bench_bunk_eligible(const RFNocWorker *worker) { return worker==NULL; }
#define rf_noc_bunk_eligible bench_bunk_eligible
