#include "dqix3ds/ctr/input.h"

#include <3ds.h>
#include <string.h>

static uint32_t s_previous_held;
static bool s_start_pressed;
static bool s_select_pressed;

void dq_input_sample(dq_host_input *out) {
    if (!out) {
        return;
    }
    memset(out, 0, sizeof *out);
    hidScanInput();
    const u32 held = hidKeysHeld();

    out->a = (held & KEY_A) != 0;
    out->b = (held & KEY_B) != 0;
    out->x = (held & KEY_X) != 0;
    out->y = (held & KEY_Y) != 0;
    out->l = (held & KEY_L) != 0;
    out->r = (held & KEY_R) != 0;
    out->start = (held & KEY_START) != 0;
    out->select = (held & KEY_SELECT) != 0;
    /* D-pad only: KEY_UP/KEY_DOWN also include Circle Pad bits, which are
     * handled separately through the analog values. */
    out->up = (held & KEY_DUP) != 0;
    out->down = (held & KEY_DDOWN) != 0;
    out->left = (held & KEY_DLEFT) != 0;
    out->right = (held & KEY_DRIGHT) != 0;

    out->native_width = 320;
    out->native_height = 240;
    touchPosition touch;
    hidTouchRead(&touch);
    out->touch_down = (held & KEY_TOUCH) != 0;
    out->touch_x = touch.px;
    out->touch_y = touch.py;

    circlePosition circle;
    hidCircleRead(&circle);
    out->pad_x = circle.dx;
    out->pad_y = circle.dy;

    s_start_pressed = (held & KEY_START) != 0 && (s_previous_held & KEY_START) == 0;
    s_select_pressed =
        (held & KEY_SELECT) != 0 && (s_previous_held & KEY_SELECT) == 0;
    s_previous_held = held;
}

void dq_input_touch_calibration(dq_touch_calibration *out) {
    if (!out) {
        return;
    }
    out->x_min = DQ_TOUCH_RAW_X_MIN;
    out->x_max = DQ_TOUCH_RAW_X_MAX;
    out->y_min = DQ_TOUCH_RAW_Y_MIN;
    out->y_max = DQ_TOUCH_RAW_Y_MAX;
}

bool dq_input_start_pressed(void) {
    return s_start_pressed;
}

bool dq_input_select_pressed(void) {
    return s_select_pressed;
}
