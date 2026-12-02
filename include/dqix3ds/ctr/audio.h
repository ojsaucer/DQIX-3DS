/* NDSP audio bootstrap.
 *
 * M1 proves the native audio path end to end with a silent, looping PCM16
 * stream and counts underruns. Sequence/SDAT playback is M8; the DSP is never
 * a hard dependency (missing dspfirm.cdc must degrade, not crash). */
#ifndef DQIX3DS_CTR_AUDIO_H
#define DQIX3DS_CTR_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

typedef struct dq_audio_status {
    bool available;
    bool initialised;
    uint32_t channels;
    uint32_t sample_rate;
    uint32_t underruns;
    uint32_t buffers_queued;
} dq_audio_status;

/* Returns true when NDSP initialised. Never fatal. */
bool dq_audio_init(void);

/* Refills and counts underruns; call once per frame. Safe when unavailable. */
void dq_audio_poll(void);

void dq_audio_get_status(dq_audio_status *out);

void dq_audio_shutdown(void);

#endif /* DQIX3DS_CTR_AUDIO_H */
