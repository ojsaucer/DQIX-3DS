/* DS input state synthesis from native 3DS input.
 *
 * Deliberately free of libctru types so the mapping is host-tested: touch
 * coordinate conversion, Circle Pad deadzone/hysteresis and D-pad synthesis
 * are the parts most likely to silently break gameplay.
 *
 * Coordinates: the DS touch screen is 256x192; the 3DS bottom screen is
 * 320x240. Both are 4:3, so the mapping is a uniform scale and is invertible.
 */
#ifndef DQIX3DS_INPUT_MAP_H
#define DQIX3DS_INPUT_MAP_H

#include <stdbool.h>
#include <stdint.h>

/* DS key bits, matching the libnds/NitroSDK order used by the game. */
#define DQ_KEY_A      0x0001u
#define DQ_KEY_B      0x0002u
#define DQ_KEY_SELECT 0x0004u
#define DQ_KEY_START  0x0008u
#define DQ_KEY_RIGHT  0x0010u
#define DQ_KEY_LEFT   0x0020u
#define DQ_KEY_UP     0x0040u
#define DQ_KEY_DOWN   0x0080u
#define DQ_KEY_R      0x0100u
#define DQ_KEY_L      0x0200u
#define DQ_KEY_X      0x0400u
#define DQ_KEY_Y      0x0800u
#define DQ_KEY_TOUCH  0x1000u
#define DQ_KEY_LID    0x2000u

#define DQ_TOUCH_W 256
#define DQ_TOUCH_H 192

/* Usable raw touch range of one bottom panel, inclusive. 3DSident on the
 * owner's New 3DS XL reports raw touch from (005,005) to (314,234): the outer
 * border of the 320x240 panel never reports, so only the usable area maps
 * onto the DS 256x192 grid and the dead border saturates at the edges. */
typedef struct dq_touch_calibration {
    int32_t x_min;
    int32_t x_max;
    int32_t y_min;
    int32_t y_max;
} dq_touch_calibration;

/* Full panel, no inset: raw 0..native_width-1 and 0..native_height-1. */
dq_touch_calibration dq_touch_calibration_full(uint32_t native_width,
                                              uint32_t native_height);

typedef struct dq_host_input {
    bool a, b, x, y, l, r, start, select;
    bool up, down, left, right;
    bool touch_down;
    int32_t touch_x, touch_y;       /* native bottom-screen pixels */
    int32_t pad_x, pad_y;           /* Circle Pad, roughly -156..156 */
    uint32_t native_width;          /* bottom screen width, e.g. 320 */
    uint32_t native_height;         /* bottom screen height, e.g. 240 */
} dq_host_input;

typedef struct dq_input_state {
    uint16_t keys;                  /* DQ_KEY_* bitfield */
    uint8_t dir8;                   /* 0=E,1=NE,2=N,3=NW,4=W,5=SW,6=S,7=SE, 0xFF=none */
    bool touch_down;
    uint16_t touch_x;               /* 0..255 */
    uint16_t touch_y;               /* 0..191 */
    int16_t analog_x;               /* -128..127, from Circle Pad */
    int16_t analog_y;
} dq_input_state;

/* Circle Pad magnitude (percent of full deflection) above which directions are
 * synthesised. Hysteresis prevents jitter at the boundary. */
#define DQ_PAD_ENTER_PERCENT 40
#define DQ_PAD_EXIT_PERCENT 28

typedef struct dq_input_mapper {
    uint8_t held_dir8;
    dq_touch_calibration touch_cal;
} dq_input_mapper;

void dq_input_mapper_init(dq_input_mapper *mapper);

/* Replaces the mapper's touch calibration. init() installs the full panel, so a
 * caller without calibration values keeps the documented uniform mapping. */
void dq_input_mapper_set_touch_calibration(dq_input_mapper *mapper,
                                         const dq_touch_calibration *cal);

/* Fills *out from *host. mapper carries the direction hysteresis across frames. */
void dq_input_map(dq_input_mapper *mapper, const dq_host_input *host,
                  dq_input_state *out);

/* Exposed for tests and diagnostics. */
uint16_t dq_input_touch_to_ds_x(int32_t native_x, uint32_t native_width);
uint16_t dq_input_touch_to_ds_y(int32_t native_y, uint32_t native_height);

/* Calibrated variants: raw values outside the usable range (and a degenerate
 * range) saturate at the edge instead of dividing by zero. */
uint16_t dq_input_touch_to_ds_x_cal(int32_t native_x,
                                   const dq_touch_calibration *cal);
uint16_t dq_input_touch_to_ds_y_cal(int32_t native_y,
                                   const dq_touch_calibration *cal);

#endif /* DQIX3DS_INPUT_MAP_H */
