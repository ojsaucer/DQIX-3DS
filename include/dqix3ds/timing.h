/* Frame-time histogram with exact percentiles at 0.25 ms resolution.
 *
 * Emulators cannot satisfy a performance gate, but the on-device packet must
 * report p50/p95/p99 and the miss count, not an average that hides stalls.
 * Buckets are 0.25 ms wide and saturate at 64 ms, which is enough to see a
 * dropped refresh (16.67/33.33 ms) and a traversal stall.
 */
#ifndef DQIX3DS_TIMING_H
#define DQIX3DS_TIMING_H

#include <stdbool.h>
#include <stdint.h>

#define DQ_TIMING_BUCKET_US 250u
#define DQ_TIMING_BUCKETS 256u      /* 0..63.75 ms */
#define DQ_TIMING_SATURATED (DQ_TIMING_BUCKETS - 1u)

typedef struct dq_timing {
    uint32_t counts[DQ_TIMING_BUCKETS];
    uint32_t total;
    uint32_t missed;
    uint64_t total_us;
    uint32_t min_us;
    uint32_t max_us;
    uint32_t budget_us;             /* deadline for one presented frame */
} dq_timing;

void dq_timing_init(dq_timing *timing, uint32_t budget_us);
void dq_timing_add(dq_timing *timing, uint32_t frame_us);
void dq_timing_reset(dq_timing *timing);

/* True when the same fixed workload finished in two thirds of the ticks or
 * fewer, i.e. at least a 1.5x work-rate gain (804 vs 268 MHz lands near 0.37).
 * A zero count is not a measurement and is rejected; an unchanged rate is 1.0
 * and is rejected too, which is what a silently failed speedup request looks
 * like. The products are 64-bit so the comparison cannot overflow. */
bool dq_timing_speedup_gain_ok(uint32_t before, uint32_t after);

/* Percentile in microseconds from the histogram, p in [0,100]. */
uint32_t dq_timing_percentile_us(const dq_timing *timing, uint32_t p);
uint32_t dq_timing_mean_us(const dq_timing *timing);
/* On-time presentations as parts-per-ten-thousand (9999 == 99.99%). */
uint32_t dq_timing_on_time_ratio_bp(const dq_timing *timing);

#endif /* DQIX3DS_TIMING_H */
