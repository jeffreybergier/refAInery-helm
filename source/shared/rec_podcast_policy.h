#ifndef RF_REC_PODCAST_POLICY_H
#define RF_REC_PODCAST_POLICY_H
/* Match rf_media_bookmark_eligible, including older offline projections. */
#define REC_POD_RESUMABLE "(p.duration>480000 AND p.position>p.duration/10 AND p.position<p.duration-p.duration/10)"
#endif
