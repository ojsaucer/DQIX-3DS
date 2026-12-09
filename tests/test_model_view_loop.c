/* CTR-325: the model view's frame loop and its close decision, run on the host.
 * This is the same code the console runs; only the GPU calls are outside it, so
 * a pass here means the loop and teardown are sound and a stall is the only
 * thing left that can hold the console. */
#include "dqix3ds/model_view_loop.h"

#include "harness.h"

#include <string.h>

static void budget_run_reaches_600_frames(void) {
    dq_model_loop loop;
    dq_model_loop_init(&loop, DQ_MODEL_LOOP_MAX_FRAMES);
    dq_model_loop_action last = DQ_MODEL_LOOP_DRAW;
    for (unsigned i = 0; i < 10000u; ++i) {
        last = dq_model_loop_step(&loop, false, true, true);
        if (last != DQ_MODEL_LOOP_DRAW) {
            break;
        }
    }
    CHECK(last == DQ_MODEL_LOOP_EXIT_BUDGET);
    CHECK(loop.frames == 600u);
    CHECK(loop.skipped == 0u);
    CHECK(!loop.stalled);
    CHECK(strcmp(dq_model_loop_exit_name(last), "frame-budget") == 0);
}

static void start_exits_immediately(void) {
    dq_model_loop loop;
    dq_model_loop_init(&loop, 600u);
    CHECK(dq_model_loop_step(&loop, false, true, true) == DQ_MODEL_LOOP_DRAW);
    const dq_model_loop_action a = dq_model_loop_step(&loop, true, true, true);
    CHECK(a == DQ_MODEL_LOOP_EXIT_START);
    CHECK(loop.frames == 1u);
    CHECK(strcmp(dq_model_loop_exit_name(a), "start") == 0);
}

static void apt_exit_is_named(void) {
    dq_model_loop loop;
    dq_model_loop_init(&loop, 600u);
    const dq_model_loop_action a = dq_model_loop_step(&loop, false, false, true);
    CHECK(a == DQ_MODEL_LOOP_EXIT_APT);
    CHECK(strcmp(dq_model_loop_exit_name(a), "apt") == 0);
}

static void refused_begins_stall_out(void) {
    dq_model_loop loop;
    dq_model_loop_init(&loop, 600u);
    dq_model_loop_action last = DQ_MODEL_LOOP_DRAW;
    for (unsigned i = 0; i < 100u; ++i) {
        last = dq_model_loop_step(&loop, false, true, false);
        if (last == DQ_MODEL_LOOP_EXIT_STALL) {
            break;
        }
    }
    CHECK(last == DQ_MODEL_LOOP_EXIT_STALL);
    CHECK(loop.stalled);
    CHECK(loop.frames == 0u);
    CHECK(loop.skipped == DQ_MODEL_LOOP_STALL_LIMIT);
    CHECK(strcmp(dq_model_loop_exit_name(last), "gpu-stall") == 0);
}

static void a_recovered_begin_resets_the_counter(void) {
    dq_model_loop loop;
    dq_model_loop_init(&loop, 600u);
    for (unsigned i = 0; i + 1u < DQ_MODEL_LOOP_STALL_LIMIT; ++i) {
        CHECK(dq_model_loop_step(&loop, false, true, false) ==
              DQ_MODEL_LOOP_SKIPPED);
    }
    CHECK(dq_model_loop_step(&loop, false, true, true) == DQ_MODEL_LOOP_DRAW);
    CHECK(loop.refused_in_row == 0u);
    CHECK(!loop.stalled);
    CHECK(loop.frames == 1u);
}

/* CTR-336: both exits. START ends the view at once and keeps reporting START,
 * so the caller can go back to the menu; the frame budget ends it with no key
 * at all. Neither path can resume drawing after it has ended. */
static void both_exits_stay_exited(void) {
    dq_model_loop loop;
    dq_model_loop_init(&loop, 600u);
    CHECK(dq_model_loop_step(&loop, false, true, true) == DQ_MODEL_LOOP_DRAW);
    CHECK(dq_model_loop_step(&loop, true, true, true) == DQ_MODEL_LOOP_EXIT_START);
    CHECK(dq_model_loop_step(&loop, true, true, true) == DQ_MODEL_LOOP_EXIT_START);
    CHECK(loop.frames == 1u);

    dq_model_loop_init(&loop, 2u);
    CHECK(dq_model_loop_step(&loop, false, true, true) == DQ_MODEL_LOOP_DRAW);
    CHECK(dq_model_loop_step(&loop, false, true, true) == DQ_MODEL_LOOP_DRAW);
    CHECK(dq_model_loop_step(&loop, false, true, true) ==
          DQ_MODEL_LOOP_EXIT_BUDGET);
    CHECK(dq_model_loop_step(&loop, false, true, true) ==
          DQ_MODEL_LOOP_EXIT_BUDGET);
}

void test_model_view_loop(void) {
    both_exits_stay_exited();
    budget_run_reaches_600_frames();
    start_exits_immediately();
    apt_exit_is_named();
    refused_begins_stall_out();
    a_recovered_begin_resets_the_counter();
}
