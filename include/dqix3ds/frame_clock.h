/* Fixed-step simulation clock.
 *
 * The original DS simulation cadence must be measured, never assumed
 * (AGENTS.md section 1). This module therefore takes the tick rate and the
 * step rate as parameters and never defines a "correct" rate itself.
 *
 * Units are integer "ticks" of an arbitrary-but-fixed frequency (the DS core
 * clock is the natural choice: 33513982 Hz, one frame = 560190 ticks).
 * Integer arithmetic keeps pacing identical across builds and avoids
 * soft-float rounding on ARM11.
 */
#ifndef DQIX3DS_FRAME_CLOCK_H
#define DQIX3DS_FRAME_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

typedef struct dq_frame_clock {
    uint64_t tick_hz;          /* frequency of the time source, nonzero */
    uint64_t step_ticks;       /* ticks per simulation step, nonzero */
    uint64_t accumulator;      /* leftover ticks below one step */
    uint32_t max_steps;        /* catch-up cap per advance, >= 1 */
    uint64_t total_steps;      /* simulation steps produced */
    uint64_t dropped_steps;    /* whole steps discarded after a stall */
    uint32_t last_steps;       /* steps produced by the most recent advance */
    uint64_t last_elapsed;     /* ticks passed to the most recent advance */
} dq_frame_clock;

/* Returns false (and leaves the clock zeroed) for invalid parameters. */
bool dq_frame_clock_init(dq_frame_clock *clock, uint64_t tick_hz,
                         uint64_t step_hz, uint32_t max_steps);

/* Advance by elapsed_ticks. Produces up to max_steps steps and stores the
 * interpolation factor for the remainder in *alpha_q16 (0..65535), which is
 * fraction of the next step already elapsed. Either output may be NULL.
 *
 * When a stall exceeds max_steps, the surplus is discarded and counted in
 * dropped_steps: never render repeated frames as if they were unique work. */
uint32_t dq_frame_clock_advance(dq_frame_clock *clock, uint64_t elapsed_ticks,
                                uint32_t *alpha_q16);

/* Convenience: elapsed microseconds converted to ticks, rounded down. */
uint32_t dq_frame_clock_advance_us(dq_frame_clock *clock, uint64_t elapsed_us,
                                   uint32_t *alpha_q16);

/* Exact ticks-per-step for a rational rate, e.g. DS 59.8261 Hz -> 560190. */
uint64_t dq_frame_clock_step_ticks(uint64_t tick_hz, uint32_t step_hz_num,
                                   uint32_t step_hz_den);

#endif /* DQIX3DS_FRAME_CLOCK_H */
