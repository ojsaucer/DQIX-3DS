/* Platform services: environment probe, monotonic time, SD access, reports.
 *
 * Time is measured with svcGetSystemTick, calibrated against svcSleepThread.
 * The tick rate is ~268.111856 MHz on both clock modes: on hardware it read
 * 268164 ticks/ms before and after osSetSpeedupEnable(true). So the tick rate
 * is measured (it must not be assumed) but it cannot reveal the CPU clock
 * mode; that is measured separately by timing a fixed integer workload. */
#ifndef DQIX3DS_CTR_SYS_H
#define DQIX3DS_CTR_SYS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/report.h"

typedef struct dq_env {
    bool is_new3ds;
    bool model_known;
    char model[24];
    char launch[8];
    uint32_t app_mem_kb;
    uint32_t app_mem_free_kb;
    uint32_t linear_free_kb;
    bool speedup_requested;
    bool speedup_enabled;      /* measured by work rate, not by tick rate */
    uint32_t ticks_per_ms;
    uint32_t cpu_mhz_nominal;  /* 804 only when the work-rate check passed */
    bool sdmc_available;
    bool dsp_available;
} dq_env;

/* Probes model, memory, clock and (on New 3DS) requests the high-speed mode.
 * Must run before dq_sys_init() writes anything; safe to call once. */
void dq_env_probe(dq_env *env);

/* Mounts SD and creates sdmc:/3ds/dqix3ds/. Returns false when SD is
 * unavailable; the caller still runs the benchmark and reports locally. */
bool dq_sys_init(void);
void dq_sys_shutdown(void);

/* Measures the panel's VBlank interval and rounds it up to the report's
 * 250 us bucket (about 16750 us on both models; the panel runs at 59.83 Hz,
 * not 60.00). Returns 0 if it could not be measured. */
uint32_t dq_sys_measure_vblank_us(void);

uint64_t dq_sys_now_ticks(void);
uint64_t dq_sys_now_us(void);
void dq_sys_sleep_ms(uint32_t milliseconds);

/* Writes the report (atomically via temp + rename) and returns the path used,
 * or NULL on failure. Never overwrites a previous run's report silently: each
 * run gets dqix3ds-report.json plus a numbered previous copy. */
const char *dq_sys_write_report(const char *json, size_t length);

/* Snapshot of a run in progress (frames, guest counters, IRQs, PC). Returns
 * false when sdmc is not mounted or the write failed (CTR-276). */
bool dq_sys_write_progress(const char *json, size_t length);

/* Fills the report's device block from the probe. */
void dq_env_fill_report(const dq_env *env, dq_device_info *out);

#endif /* DQIX3DS_CTR_SYS_H */
