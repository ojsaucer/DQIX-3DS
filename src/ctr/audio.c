#include "dqix3ds/ctr/audio.h"

#include <3ds.h>
#include <string.h>

#define DQ_AUDIO_SAMPLE_RATE 32728
#define DQ_AUDIO_FRAMES 1024u
#define DQ_AUDIO_CHANNELS 2u
#define DQ_AUDIO_BUFFERS 2u

static dq_audio_status s_status;
static ndspWaveBuf s_waves[DQ_AUDIO_BUFFERS];
static int16_t *s_samples;
static size_t s_samples_bytes;
static bool s_ready;
static bool s_was_playing;

bool dq_audio_init(void) {
    memset(&s_status, 0, sizeof s_status);
    s_status.sample_rate = DQ_AUDIO_SAMPLE_RATE;

    const Result rc = ndspInit();
    if (R_FAILED(rc)) {
        /* Missing dspfirm.cdc or DSP service unavailable: degrade, never crash. */
        s_status.available = false;
        return false;
    }
    s_status.initialised = true;

    s_samples_bytes = sizeof(int16_t) * DQ_AUDIO_FRAMES * DQ_AUDIO_CHANNELS *
                      DQ_AUDIO_BUFFERS;
    s_samples = (int16_t *)linearAlloc(s_samples_bytes);
    if (!s_samples) {
        ndspExit();
        s_status.initialised = false;
        s_status.available = false;
        return false;
    }
    memset(s_samples, 0, s_samples_bytes);
    GSPGPU_FlushDataCache(s_samples, s_samples_bytes);

    ndspChnSetInterp(0, NDSP_INTERP_NONE);
    ndspChnSetRate(0, (float)DQ_AUDIO_SAMPLE_RATE);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);

    const size_t one_buffer = sizeof(int16_t) * DQ_AUDIO_FRAMES * DQ_AUDIO_CHANNELS;
    for (unsigned i = 0; i < DQ_AUDIO_BUFFERS; i++) {
        memset(&s_waves[i], 0, sizeof s_waves[i]);
        /* libctru converts the virtual address with osConvertVirtToPhys when
         * the buffer is queued (source/ndsp/ndsp-channel.c). */
        s_waves[i].data_vaddr = s_samples + (i * one_buffer) / sizeof(int16_t);
        s_waves[i].nsamples = DQ_AUDIO_FRAMES;
        s_waves[i].looping = false;
        ndspChnWaveBufAdd(0, &s_waves[i]);
        s_status.buffers_queued++;
    }
    s_status.channels = 1;
    s_status.available = true;
    s_ready = true;
    return true;
}

void dq_audio_poll(void) {
    if (!s_ready) {
        return;
    }
    /* Requeue finished buffers. With two 1024-frame buffers at 32728 Hz a
     * frame has ~31 ms of audio, so a 60 Hz poll has ample margin; a missed
     * requeue is a real underrun and is counted. */
    for (unsigned i = 0; i < DQ_AUDIO_BUFFERS; i++) {
        if (s_waves[i].status == NDSP_WBUF_DONE) {
            GSPGPU_FlushDataCache(s_samples, s_samples_bytes);
            ndspChnWaveBufAdd(0, &s_waves[i]);
            s_status.buffers_queued++;
        }
    }
    /* Count only a transition from playing to stopped: the channel is not
     * playing for the first frames while the DSP starts, which is not an
     * underrun and must not pollute the report. */
    if (ndspChnIsPlaying(0)) {
        s_was_playing = true;
    } else if (s_was_playing) {
        s_status.underruns++;
        s_was_playing = false;
    }
}

void dq_audio_get_status(dq_audio_status *out) {
    if (out) {
        *out = s_status;
    }
}

void dq_audio_shutdown(void) {
    if (s_status.initialised) {
        ndspExit();
        s_status.initialised = false;
    }
    if (s_samples) {
        linearFree(s_samples);
        s_samples = NULL;
    }
    s_ready = false;
    s_status.available = false;
}
