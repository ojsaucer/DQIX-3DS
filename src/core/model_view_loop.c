#include "dqix3ds/model_view_loop.h"

#include <stddef.h>

void dq_model_loop_init(dq_model_loop *loop, uint32_t max_frames) {
    if (loop == NULL) {
        return;
    }
    loop->frames = 0u;
    loop->skipped = 0u;
    loop->refused_in_row = 0u;
    loop->max_frames = max_frames != 0u ? max_frames : DQ_MODEL_LOOP_MAX_FRAMES;
    loop->stalled = false;
}

dq_model_loop_action dq_model_loop_step(dq_model_loop *loop, bool start_down,
                                        bool apt_alive, bool frame_begin_ok) {
    if (loop == NULL) {
        return DQ_MODEL_LOOP_EXIT_APT;
    }
    if (!apt_alive) {
        return DQ_MODEL_LOOP_EXIT_APT;
    }
    if (start_down) {
        return DQ_MODEL_LOOP_EXIT_START;
    }
    if (loop->frames >= loop->max_frames) {
        return DQ_MODEL_LOOP_EXIT_BUDGET;
    }
    if (!frame_begin_ok) {
        loop->skipped += 1u;
        loop->refused_in_row += 1u;
        if (loop->refused_in_row >= DQ_MODEL_LOOP_STALL_LIMIT) {
            loop->stalled = true;
            return DQ_MODEL_LOOP_EXIT_STALL;
        }
        return DQ_MODEL_LOOP_SKIPPED;
    }
    loop->refused_in_row = 0u;
    loop->frames += 1u;
    return DQ_MODEL_LOOP_DRAW;
}

const char *dq_model_loop_exit_name(dq_model_loop_action action) {
    switch (action) {
    case DQ_MODEL_LOOP_EXIT_START:
        return "start";
    case DQ_MODEL_LOOP_EXIT_APT:
        return "apt";
    case DQ_MODEL_LOOP_EXIT_BUDGET:
        return "frame-budget";
    case DQ_MODEL_LOOP_EXIT_STALL:
        return "gpu-stall";
    case DQ_MODEL_LOOP_DRAW:
    case DQ_MODEL_LOOP_SKIPPED:
    default:
        return "running";
    }
}
