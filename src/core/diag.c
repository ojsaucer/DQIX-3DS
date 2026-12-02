#include "dqix3ds/diag.h"

#include <string.h>

void dq_diag_init(dq_diag *diag) {
    if (diag) {
        memset(diag, 0, sizeof *diag);
    }
}

void dq_diag_event(dq_diag *diag, dq_diag_code code, int32_t arg, uint64_t t_us) {
    if (!diag) {
        return;
    }
    if ((unsigned)code >= DQ_DIAG_CODE_MAX) {
        diag->dropped++;
        return;
    }
    dq_diag_entry *slot = &diag->events[diag->head];
    slot->t_us = t_us;
    slot->arg = arg;
    slot->code = (uint8_t)code;
    slot->reserved[0] = slot->reserved[1] = slot->reserved[2] = 0;
    diag->head = (diag->head + 1u) % DQ_DIAG_EVENTS;
    if (diag->count < DQ_DIAG_EVENTS) {
        diag->count++;
    }
    diag->counters[code]++;
}

uint32_t dq_diag_count(const dq_diag *diag, dq_diag_code code) {
    if (!diag || (unsigned)code >= DQ_DIAG_CODE_MAX) {
        return 0;
    }
    return diag->counters[code];
}

const dq_diag_entry *dq_diag_at(const dq_diag *diag, uint32_t index) {
    if (!diag || index >= diag->count) {
        return NULL;
    }
    const uint32_t oldest = (diag->head + DQ_DIAG_EVENTS - diag->count) % DQ_DIAG_EVENTS;
    return &diag->events[(oldest + index) % DQ_DIAG_EVENTS];
}

const char *dq_diag_code_str(dq_diag_code code) {
    switch (code) {
    case DQ_DIAG_BOOT: return "boot";
    case DQ_DIAG_ENV_PROBED: return "env_probed";
    case DQ_DIAG_DISPLAY_READY: return "display_ready";
    case DQ_DIAG_AUDIO_READY: return "audio_ready";
    case DQ_DIAG_AUDIO_UNAVAILABLE: return "audio_unavailable";
    case DQ_DIAG_ASSET_PACK_OPEN: return "asset_pack_open";
    case DQ_DIAG_ASSET_PACK_REJECTED: return "asset_pack_rejected";
    case DQ_DIAG_FRAME_STALL: return "frame_stall";
    case DQ_DIAG_APT_PAUSE: return "apt_pause";
    case DQ_DIAG_APT_RESUME: return "apt_resume";
    case DQ_DIAG_SHUTDOWN: return "shutdown";
    default: return "unknown";
    }
}
