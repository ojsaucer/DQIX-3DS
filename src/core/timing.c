#include "dqix3ds/timing.h"

#include <string.h>

bool dq_timing_speedup_gain_ok(uint32_t before, uint32_t after) {
    return before != 0u && after != 0u &&
           (uint64_t)after * 3u <= (uint64_t)before * 2u;
}

void dq_timing_init(dq_timing *timing, uint32_t budget_us) {
    if (!timing) {
        return;
    }
    memset(timing, 0, sizeof *timing);
    timing->budget_us = budget_us;
    timing->min_us = UINT32_MAX;
}

void dq_timing_reset(dq_timing *timing) {
    if (!timing) {
        return;
    }
    const uint32_t budget = timing->budget_us;
    memset(timing, 0, sizeof *timing);
    timing->budget_us = budget;
    timing->min_us = UINT32_MAX;
}

void dq_timing_add(dq_timing *timing, uint32_t frame_us) {
    if (!timing) {
        return;
    }
    uint32_t bucket = frame_us / DQ_TIMING_BUCKET_US;
    if (bucket >= DQ_TIMING_BUCKETS) {
        bucket = DQ_TIMING_SATURATED;
    }
    timing->counts[bucket]++;
    timing->total++;
    timing->total_us += frame_us;
    if (frame_us < timing->min_us) {
        timing->min_us = frame_us;
    }
    if (frame_us > timing->max_us) {
        timing->max_us = frame_us;
    }
    if (timing->budget_us != 0 && frame_us > timing->budget_us) {
        timing->missed++;
    }
}

uint32_t dq_timing_percentile_us(const dq_timing *timing, uint32_t p) {
    if (!timing || timing->total == 0) {
        return 0;
    }
    if (p > 100) {
        p = 100;
    }
    uint64_t rank = ((uint64_t)p * timing->total + 99u) / 100u;
    if (rank == 0) {
        rank = 1;
    }
    uint32_t seen = 0;
    for (uint32_t i = 0; i < DQ_TIMING_BUCKETS; i++) {
        seen += timing->counts[i];
        if (seen >= rank) {
            /* Report the bucket's upper edge: a conservative deadline that
             * never understates a frame time. */
            return (i + 1) * DQ_TIMING_BUCKET_US;
        }
    }
    return timing->max_us;
}

uint32_t dq_timing_mean_us(const dq_timing *timing) {
    if (!timing || timing->total == 0) {
        return 0;
    }
    return (uint32_t)(timing->total_us / timing->total);
}

uint32_t dq_timing_on_time_ratio_bp(const dq_timing *timing) {
    if (!timing || timing->total == 0) {
        return 0;
    }
    const uint32_t on_time = timing->total - timing->missed;
    return (uint32_t)(((uint64_t)on_time * 10000u) / timing->total);
}
