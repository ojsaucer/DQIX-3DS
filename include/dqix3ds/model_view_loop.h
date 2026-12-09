#ifndef DQIX3DS_MODEL_VIEW_LOOP_H
#define DQIX3DS_MODEL_VIEW_LOOP_H

/* The model view's frame loop as a decision function (CTR-325).
 *
 * The loop is the part of the view that a host can run: it decides, from the
 * input, the app state and whether the GPU accepted a frame, what to do next.
 * Keeping it out of the libctru file means the 600-frame budget, the START exit
 * and the stalled-GPU exit are proven on the host and the GPU step is the only
 * part left to the console. */
#include <stdbool.h>
#include <stdint.h>

#define DQ_MODEL_LOOP_MAX_FRAMES 600u
/* Consecutive refused frame begins that mean the GPU is stuck rather than busy.
 * The console showed 3849 in a row; 30 is enough to tell that apart from a slow
 * frame and leaves the close path plenty of room. */
#define DQ_MODEL_LOOP_STALL_LIMIT 30u

typedef enum dq_model_loop_action {
    DQ_MODEL_LOOP_DRAW = 0, /* begin refused: call it a skip and loop again */
    DQ_MODEL_LOOP_SKIPPED,  /* draw this frame now */
    DQ_MODEL_LOOP_EXIT_START,
    DQ_MODEL_LOOP_EXIT_APT,
    DQ_MODEL_LOOP_EXIT_BUDGET,
    DQ_MODEL_LOOP_EXIT_STALL
} dq_model_loop_action;

typedef struct dq_model_loop {
    uint32_t frames;         /* frames submitted */
    uint32_t skipped;        /* frame begins refused by the GPU */
    uint32_t refused_in_row; /* consecutive refusals */
    uint32_t max_frames;
    bool stalled; /* the GPU has stopped releasing frames */
} dq_model_loop;

void dq_model_loop_init(dq_model_loop *loop, uint32_t max_frames);

/* One step. `start_down` is hidKeysDown() & KEY_START, `apt_alive` comes from
 * aptMainLoop, and `frame_begin_ok` is the result of the frame-begin call, or
 * true when the caller has no GPU (the host path). */
dq_model_loop_action dq_model_loop_step(dq_model_loop *loop, bool start_down,
                                       bool apt_alive, bool frame_begin_ok);

const char *dq_model_loop_exit_name(dq_model_loop_action action);

#endif
