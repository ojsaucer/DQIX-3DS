#include "dqix3ds/ctr/sys.h"

#include "dqix3ds/timing.h"

#include <3ds.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define DQ_REPORT_DIR "/3ds/dqix3ds"
#define DQ_REPORT_PATH DQ_REPORT_DIR "/dqix3ds-report.json"
#define DQ_REPORT_TMP DQ_REPORT_DIR "/dqix3ds-report.json.tmp"
#define DQ_REPORT_PREV DQ_REPORT_DIR "/dqix3ds-report.prev.json"
/* A long guest run writes this every few hundred frames, so a run that stalls
 * still leaves evidence of how far it got (CTR-276). It is a snapshot, not a
 * result: the report above is the only document the gate reads. */
#define DQ_PROGRESS_PATH DQ_REPORT_DIR "/dqix3ds-progress.json"
#define DQ_PROGRESS_TMP DQ_REPORT_DIR "/dqix3ds-progress.json.tmp"

static uint32_t s_ticks_per_ms = 268000;
static bool s_sdmc;

/* Fixed integer workload used to compare CPU speed before and after requesting
 * the New 3DS high-speed mode. The tick counter itself does not change rate,
 * so identical work taking fewer ticks is the only local evidence available. */
#define DQ_SPEEDUP_WORK_ITERS 262144u

static uint32_t measure_work_ticks(uint32_t iterations) {
    volatile uint32_t acc = 1u;
    const uint64_t start = svcGetSystemTick();
    for (uint32_t i = 0; i < iterations; i++) {
        acc = acc * 1664525u + 1013904223u;
    }
    const uint64_t end = svcGetSystemTick();
    (void)acc;
    return (uint32_t)(end - start);
}

static uint32_t measure_ticks_per_ms(void) {
    const uint64_t start = svcGetSystemTick();
    svcSleepThread(50000000LL); /* 50 ms: long enough to average scheduler jitter */
    const uint64_t end = svcGetSystemTick();
    const uint64_t delta = end - start;
    const uint64_t per_ms = delta / 50u;
    if (per_ms == 0 || per_ms > UINT32_MAX) {
        return 0;
    }
    return (uint32_t)per_ms;
}

uint32_t dq_sys_measure_vblank_us(void) {
    enum { SAMPLES = 4 };
    /* Discard the first interval: the event may already be pending. */
    gspWaitForVBlank();
    uint64_t prev = svcGetSystemTick();
    uint64_t total = 0;
    unsigned used = 0;
    for (unsigned i = 0; i < SAMPLES; i++) {
        gspWaitForVBlank();
        const uint64_t now = svcGetSystemTick();
        const uint64_t delta = now - prev;
        prev = now;
        if (delta != 0) {
            total += delta;
            used++;
        }
    }
    if (used == 0) {
        return 0;
    }
    const uint64_t avg = total / used;
    uint32_t us = (uint32_t)((avg * 1000ull) / s_ticks_per_ms);
    /* Round up to the 250 us histogram bucket: the budget must never mark a
     * frame late for landing on the bucket edge it is reported in. */
    us = ((us + 249u) / 250u) * 250u;
    return us;
}

static const char *model_name(u8 model, bool *new3ds) {
    switch (model) {
    case CFG_MODEL_3DS: *new3ds = false; return "old3ds";
    case CFG_MODEL_3DSXL: *new3ds = false; return "old3ds_xl";
    case CFG_MODEL_2DS: *new3ds = false; return "2ds";
    case CFG_MODEL_N3DS: *new3ds = true; return "new3ds";
    case CFG_MODEL_N3DSXL: *new3ds = true; return "new3ds_xl";
    case CFG_MODEL_N2DSXL: *new3ds = true; return "new2ds_xl";
    default: return "unknown";
    }
}

void dq_env_probe(dq_env *env) {
    if (!env) {
        return;
    }
    memset(env, 0, sizeof *env);
    strcpy(env->model, "unknown");
    strcpy(env->launch, envIsHomebrew() ? "3dsx" : "cia");

    bool new3ds = false;
    APT_CheckNew3DS(&new3ds);

    if (R_SUCCEEDED(cfguInit())) {
        u8 model = 0xFF;
        if (R_SUCCEEDED(CFGU_GetSystemModel(&model))) {
            bool model_new = false;
            const char *name = model_name(model, &model_new);
            if (strcmp(name, "unknown") != 0) {
                strncpy(env->model, name, sizeof env->model - 1);
                env->model_known = true;
                new3ds = model_new;
            }
        }
        cfguExit();
    }
    env->is_new3ds = new3ds;

    env->app_mem_kb = osGetMemRegionSize(MEMREGION_APPLICATION) / 1024u;
    env->app_mem_free_kb = osGetMemRegionFree(MEMREGION_APPLICATION) / 1024u;
    env->linear_free_kb = linearSpaceFree() / 1024u;

    env->ticks_per_ms = measure_ticks_per_ms();
    if (env->ticks_per_ms == 0) {
        env->ticks_per_ms = 268000;
    }
    s_ticks_per_ms = env->ticks_per_ms;

    if (env->is_new3ds) {
        env->speedup_requested = true;
        (void)measure_work_ticks(DQ_SPEEDUP_WORK_ITERS); /* warm caches */
        const uint32_t before = measure_work_ticks(DQ_SPEEDUP_WORK_ITERS);
        osSetSpeedupEnable(true);
        (void)measure_work_ticks(DQ_SPEEDUP_WORK_ITERS);
        const uint32_t after = measure_work_ticks(DQ_SPEEDUP_WORK_ITERS);
        /* Require at least a 1.5x work-rate gain: the same work must finish in
         * two thirds of the ticks or fewer. A silent failure leaves the ratio
         * near 1.0 and is rejected, while a real speedup lands near 1/2.7.
         * The predicate is host-tested (dq_timing_speedup_gain_ok): the
         * earlier inline comparison accepted an unchanged rate, which is
         * exactly what a failed request looks like. */
        env->speedup_enabled = dq_timing_speedup_gain_ok(before, after);
    }
    env->cpu_mhz_nominal =
        env->is_new3ds && env->speedup_enabled ? 804u : 268u;
}

bool dq_sys_init(void) {
    /* libctru mounts the sdmc archive during library init; there is no
     * sdmcInit in current revisions (see services/fs.h). A writable report
     * directory is the real test of SD availability. */
    mkdir("/3ds", 0777);
    if (mkdir(DQ_REPORT_DIR, 0777) != 0 && errno != EEXIST) {
        s_sdmc = false;
        return false;
    }
    s_sdmc = true;
    return true;
}

void dq_sys_shutdown(void) {
    s_sdmc = false;
}

uint64_t dq_sys_now_ticks(void) {
    return svcGetSystemTick();
}

uint64_t dq_sys_now_us(void) {
    return (svcGetSystemTick() * 1000ull) / s_ticks_per_ms;
}

void dq_sys_sleep_ms(uint32_t milliseconds) {
    svcSleepThread((int64_t)milliseconds * 1000000ll);
}

static bool write_file(const char *path, const char *json, size_t length) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return false;
    }
    const size_t written = fwrite(json, 1, length, fp);
    const bool ok = written == length;
    if (fflush(fp) != 0) {
        fclose(fp);
        return false;
    }
    if (fclose(fp) != 0) {
        return false;
    }
    return ok;
}

bool dq_sys_write_progress(const char *json, size_t length) {
    if (!s_sdmc || !json) {
        return false;
    }
    if (!write_file(DQ_PROGRESS_TMP, json, length)) {
        return false;
    }
    if (rename(DQ_PROGRESS_TMP, DQ_PROGRESS_PATH) != 0) {
        return false;
    }
    return true;
}

const char *dq_sys_write_report(const char *json, size_t length) {
    if (!s_sdmc || !json) {
        return NULL;
    }
    if (!write_file(DQ_REPORT_TMP, json, length)) {
        return NULL;
    }
    /* Keep the previous run instead of losing it to a partial write. */
    remove(DQ_REPORT_PREV);
    rename(DQ_REPORT_PATH, DQ_REPORT_PREV);
    if (rename(DQ_REPORT_TMP, DQ_REPORT_PATH) != 0) {
        return NULL;
    }
    return DQ_REPORT_PATH;
}

void dq_env_fill_report(const dq_env *env, dq_device_info *out) {
    if (!env || !out) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->model = env->model;
    out->launch = env->launch;
    out->is_new3ds = env->is_new3ds;
    out->stereo = false;
    out->speedup_requested = env->speedup_requested;
    out->speedup_enabled = env->speedup_enabled;
    out->dsp_available = env->dsp_available;
    out->app_mem_kb = env->app_mem_kb;
    out->app_mem_free_kb = env->app_mem_free_kb;
    out->linear_free_kb = env->linear_free_kb;
    out->ticks_per_ms = env->ticks_per_ms;
    out->cpu_mhz_nominal = env->cpu_mhz_nominal;
    out->display_mode = "top-console/bottom-rgb565";
}
