/* On-device diagnostic ring and counters.
 *
 * Logging per frame is forbidden by the measurement protocol; events are
 * buffered with a monotonic timestamp and dumped after a run or on failure.
 */
#ifndef DQIX3DS_DIAG_H
#define DQIX3DS_DIAG_H

#include <stdbool.h>
#include <stdint.h>

#define DQ_DIAG_EVENTS 64

typedef enum dq_diag_code {
    DQ_DIAG_BOOT = 0,
    DQ_DIAG_ENV_PROBED,
    DQ_DIAG_DISPLAY_READY,
    DQ_DIAG_AUDIO_READY,
    DQ_DIAG_AUDIO_UNAVAILABLE,
    DQ_DIAG_ASSET_PACK_OPEN,
    DQ_DIAG_ASSET_PACK_REJECTED,
    DQ_DIAG_FRAME_STALL,
    DQ_DIAG_APT_PAUSE,
    DQ_DIAG_APT_RESUME,
    DQ_DIAG_SHUTDOWN,
    DQ_DIAG_CODE_MAX
} dq_diag_code;

typedef struct dq_diag_entry {
    uint64_t t_us;
    int32_t arg;
    uint8_t code;
    uint8_t reserved[3];
} dq_diag_entry;

typedef struct dq_diag {
    dq_diag_entry events[DQ_DIAG_EVENTS];
    uint32_t head;   /* next slot */
    uint32_t count;  /* valid entries, capped at DQ_DIAG_EVENTS */
    uint32_t counters[DQ_DIAG_CODE_MAX];
    uint32_t dropped;
} dq_diag;

void dq_diag_init(dq_diag *diag);
void dq_diag_event(dq_diag *diag, dq_diag_code code, int32_t arg, uint64_t t_us);
uint32_t dq_diag_count(const dq_diag *diag, dq_diag_code code);
/* Oldest-to-newest access; index 0 is the oldest retained event. */
const dq_diag_entry *dq_diag_at(const dq_diag *diag, uint32_t index);
const char *dq_diag_code_str(dq_diag_code code);

#endif /* DQIX3DS_DIAG_H */
