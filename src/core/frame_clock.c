#include "dqix3ds/frame_clock.h"

#include <string.h>

bool dq_frame_clock_init(dq_frame_clock *clock, uint64_t tick_hz,
                         uint64_t step_hz, uint32_t max_steps) {
    if (!clock || tick_hz == 0 || step_hz == 0 || max_steps == 0) {
        return false;
    }
    memset(clock, 0, sizeof *clock);
    clock->tick_hz = tick_hz;
    clock->step_ticks = (tick_hz + step_hz / 2) / step_hz;
    if (clock->step_ticks == 0) {
        clock->step_ticks = 1;
    }
    clock->max_steps = max_steps;
    return true;
}

uint32_t dq_frame_clock_advance(dq_frame_clock *clock, uint64_t elapsed_ticks,
                                uint32_t *alpha_q16) {
    if (!clock || clock->step_ticks == 0) {
        if (alpha_q16) {
            *alpha_q16 = 0;
        }
        return 0;
    }

    clock->last_elapsed = elapsed_ticks;
    clock->accumulator += elapsed_ticks;

    uint32_t steps = 0;
    while (clock->accumulator >= clock->step_ticks && steps < clock->max_steps) {
        clock->accumulator -= clock->step_ticks;
        steps++;
    }

    /* A stall longer than the catch-up budget must not be repaid later: that
     * would fast-forward the game and change simulation timing. Discard the
     * surplus and account for it. */
    if (clock->accumulator >= clock->step_ticks) {
        const uint64_t surplus_steps = clock->accumulator / clock->step_ticks;
        clock->dropped_steps += surplus_steps;
        clock->accumulator -= surplus_steps * clock->step_ticks;
    }

    clock->total_steps += steps;
    clock->last_steps = steps;

    if (alpha_q16) {
        const uint64_t alpha = (clock->accumulator << 16) / clock->step_ticks;
        *alpha_q16 = (uint32_t)(alpha > 65535u ? 65535u : alpha);
    }
    return steps;
}

uint32_t dq_frame_clock_advance_us(dq_frame_clock *clock, uint64_t elapsed_us,
                                   uint32_t *alpha_q16) {
    if (!clock) {
        if (alpha_q16) {
            *alpha_q16 = 0;
        }
        return 0;
    }
    const uint64_t ticks = (elapsed_us * clock->tick_hz) / 1000000ull;
    return dq_frame_clock_advance(clock, ticks, alpha_q16);
}

uint64_t dq_frame_clock_step_ticks(uint64_t tick_hz, uint32_t step_hz_num,
                                   uint32_t step_hz_den) {
    if (tick_hz == 0 || step_hz_num == 0) {
        return 0;
    }
    if (step_hz_den == 0) {
        step_hz_den = 1;
    }
    const uint64_t numerator = tick_hz * step_hz_den;
    const uint64_t denominator = step_hz_num;
    return (numerator + denominator / 2) / denominator;
}
