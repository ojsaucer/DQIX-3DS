#include "dqix3ds/input_map.h"

#include <string.h>

/* Circle Pad full deflection in libctru units. */
#define DQ_PAD_FULL 156

static int32_t clamp_i32(int32_t value, int32_t min, int32_t max) {
    if (value < min) {
        return min;
    }
    if (value > max) {
        return max;
    }
    return value;
}

static int32_t abs_i32(int32_t value) {
    return value < 0 ? -value : value;
}

void dq_input_mapper_init(dq_input_mapper *mapper) {
    if (mapper) {
        memset(mapper, 0, sizeof *mapper);
        mapper->held_dir8 = 0xFF;
    }
}

uint16_t dq_input_touch_to_ds_x(int32_t native_x, uint32_t native_width) {
    if (native_width == 0) {
        return 0;
    }
    int32_t x = (int32_t)(((int64_t)native_x * DQ_TOUCH_W) / (int32_t)native_width);
    x = clamp_i32(x, 0, DQ_TOUCH_W - 1);
    return (uint16_t)x;
}

uint16_t dq_input_touch_to_ds_y(int32_t native_y, uint32_t native_height) {
    if (native_height == 0) {
        return 0;
    }
    int32_t y = (int32_t)(((int64_t)native_y * DQ_TOUCH_H) / (int32_t)native_height);
    y = clamp_i32(y, 0, DQ_TOUCH_H - 1);
    return (uint16_t)y;
}

/* Direction index convention: 0=E, 1=NE, 2=N, 3=NW, 4=W, 5=SW, 6=S, 7=SE.
 * Screen coordinates have y growing downwards, so north is negative y. */
static uint8_t direction_from_pad(int32_t x, int32_t y, int32_t magnitude) {
    const int32_t ax = abs_i32(x);
    const int32_t ay = abs_i32(y);
    if (magnitude == 0) {
        return 0xFF;
    }

    const bool east = x > 0;
    const bool north = y < 0;

    if (ax > 2 * ay) {
        return east ? 0 : 4;
    }
    if (ay > 2 * ax) {
        return north ? 2 : 6;
    }
    if (east) {
        return north ? 1 : 7;
    }
    return north ? 3 : 5;
}

static uint16_t direction_keys(uint8_t dir8) {
    switch (dir8) {
    case 0: return DQ_KEY_RIGHT;
    case 1: return (uint16_t)(DQ_KEY_UP | DQ_KEY_RIGHT);
    case 2: return DQ_KEY_UP;
    case 3: return (uint16_t)(DQ_KEY_UP | DQ_KEY_LEFT);
    case 4: return DQ_KEY_LEFT;
    case 5: return (uint16_t)(DQ_KEY_DOWN | DQ_KEY_LEFT);
    case 6: return DQ_KEY_DOWN;
    case 7: return (uint16_t)(DQ_KEY_DOWN | DQ_KEY_RIGHT);
    default: return 0;
    }
}

void dq_input_map(dq_input_mapper *mapper, const dq_host_input *host,
                  dq_input_state *out) {
    if (!out) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->dir8 = 0xFF;
    if (!host) {
        return;
    }
    if (!mapper) {
        static dq_input_mapper fallback;
        static bool initialised;
        if (!initialised) {
            dq_input_mapper_init(&fallback);
            initialised = true;
        }
        mapper = &fallback;
    }

    uint16_t keys = 0;
    if (host->a) keys |= DQ_KEY_A;
    if (host->b) keys |= DQ_KEY_B;
    if (host->x) keys |= DQ_KEY_X;
    if (host->y) keys |= DQ_KEY_Y;
    if (host->l) keys |= DQ_KEY_L;
    if (host->r) keys |= DQ_KEY_R;
    if (host->start) keys |= DQ_KEY_START;
    if (host->select) keys |= DQ_KEY_SELECT;
    if (host->up) keys |= DQ_KEY_UP;
    if (host->down) keys |= DQ_KEY_DOWN;
    if (host->left) keys |= DQ_KEY_LEFT;
    if (host->right) keys |= DQ_KEY_RIGHT;

    /* Circle Pad: analog values are always exposed, and a direction is
     * synthesised with hysteresis so walking does not jitter at the rim. */
    const int32_t pad_x = clamp_i32(host->pad_x, -DQ_PAD_FULL, DQ_PAD_FULL);
    const int32_t pad_y = clamp_i32(host->pad_y, -DQ_PAD_FULL, DQ_PAD_FULL);
    const int32_t magnitude = abs_i32(pad_x) > abs_i32(pad_y) ? abs_i32(pad_x)
                                                              : abs_i32(pad_y);
    const int32_t enter = (DQ_PAD_FULL * DQ_PAD_ENTER_PERCENT) / 100;
    const int32_t exit = (DQ_PAD_FULL * DQ_PAD_EXIT_PERCENT) / 100;

    if (magnitude >= enter) {
        mapper->held_dir8 = direction_from_pad(pad_x, pad_y, magnitude);
    } else if (magnitude < exit) {
        mapper->held_dir8 = 0xFF;
    }
    if (mapper->held_dir8 != 0xFF) {
        keys |= direction_keys(mapper->held_dir8);
    }

    out->analog_x = (int16_t)clamp_i32((pad_x * 128) / DQ_PAD_FULL, -128, 127);
    out->analog_y = (int16_t)clamp_i32((pad_y * 128) / DQ_PAD_FULL, -128, 127);
    out->dir8 = mapper->held_dir8;

    if (host->touch_down && host->native_width > 0 && host->native_height > 0) {
        out->touch_down = true;
        out->touch_x = dq_input_touch_to_ds_x(host->touch_x, host->native_width);
        out->touch_y = dq_input_touch_to_ds_y(host->touch_y, host->native_height);
        keys |= DQ_KEY_TOUCH;
    }

    out->keys = keys;
}
