/* Native input sampling: fills the abstract host input from libctru HID.
 * The mapping to DS keys/touch lives in src/core/input_map.c so it is tested
 * on the host. */
#ifndef DQIX3DS_CTR_INPUT_H
#define DQIX3DS_CTR_INPUT_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/input_map.h"

/* Samples HID once. Must be called once per frame, late (just before the
 * simulation step) to minimise input latency. */
void dq_input_sample(dq_host_input *out);

/* True when START was pressed since the previous sample. */
bool dq_input_start_pressed(void);

/* True when SELECT was pressed since the previous sample. */
bool dq_input_select_pressed(void);

#endif /* DQIX3DS_CTR_INPUT_H */
