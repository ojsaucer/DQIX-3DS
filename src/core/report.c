#include "dqix3ds/report.h"

#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/json.h"
#include "dqix3ds/version.h"

#include <stdio.h>
#include <string.h>

bool dq_report_write(char *buf, size_t cap, const dq_report *report) {
    if (!buf || cap == 0 || !report) {
        return false;
    }
    dq_json json;
    dq_json_init(&json, buf, cap);

    dq_json_obj_begin(&json, NULL);
    dq_json_u32(&json, "schema", DQIX3DS_REPORT_SCHEMA);
    dq_json_str(&json, "tool", "dqix3ds");
    dq_json_str(&json, "version", DQIX3DS_VERSION);
    dq_json_str(&json, "build_id", DQIX3DS_BUILD_ID);
    dq_json_str(&json, "test_id", report->test_id);
    dq_json_str(&json, "workload", report->workload);
    dq_json_str(&json, "result", report->result);
    if (report->skipped != NULL) {
        dq_json_str(&json, "skipped", report->skipped);
    }

    dq_json_obj_begin(&json, "frame");
    dq_json_u32(&json, "frames", report->frames);
    dq_json_u32(&json, "sim_steps", report->sim_steps);
    dq_json_u32(&json, "dropped_steps", report->dropped_steps);
    dq_json_u32(&json, "budget_us", report->timing.budget_us);
    dq_json_u32(&json, "p50_us", dq_timing_percentile_us(&report->timing, 50));
    dq_json_u32(&json, "p95_us", dq_timing_percentile_us(&report->timing, 95));
    dq_json_u32(&json, "p99_us", dq_timing_percentile_us(&report->timing, 99));
    dq_json_u32(&json, "min_us", report->timing.min_us == UINT32_MAX ? 0
                                                                     : report->timing.min_us);
    dq_json_u32(&json, "max_us", report->timing.max_us);
    dq_json_u32(&json, "mean_us", dq_timing_mean_us(&report->timing));
    dq_json_u32(&json, "missed", report->timing.missed);
    dq_json_u32(&json, "on_time_bp", dq_timing_on_time_ratio_bp(&report->timing));
    dq_json_obj_end(&json);

    dq_json_obj_begin(&json, "device");
    dq_json_str(&json, "model", report->device.model);
    dq_json_str(&json, "launch", report->device.launch);
    dq_json_bool(&json, "new3ds", report->device.is_new3ds);
    dq_json_bool(&json, "stereo", report->device.stereo);
    dq_json_bool(&json, "speedup_requested", report->device.speedup_requested);
    dq_json_bool(&json, "speedup_enabled", report->device.speedup_enabled);
    dq_json_u32(&json, "app_mem_kb", report->device.app_mem_kb);
    dq_json_u32(&json, "app_mem_free_kb", report->device.app_mem_free_kb);
    dq_json_u32(&json, "linear_free_kb", report->device.linear_free_kb);
    dq_json_u32(&json, "ticks_per_ms", report->device.ticks_per_ms);
    dq_json_u32(&json, "cpu_mhz_nominal", report->device.cpu_mhz_nominal);
    dq_json_str(&json, "display_mode", report->device.display_mode);
    dq_json_obj_end(&json);

    /* Optional M2 differential-gate digests (M2-111): only a digest that was
     * actually computed is written, so a run without one keeps the previous
     * document's exact bytes. */
    if (report->digests != NULL &&
        (report->digests->cpu != NULL || report->digests->memory != NULL ||
         report->digests->render != NULL)) {
        dq_json_obj_begin(&json, "digests");
        if (report->digests->cpu != NULL) {
            dq_json_str(&json, "cpu", report->digests->cpu);
        }
        if (report->digests->memory != NULL) {
            dq_json_str(&json, "memory", report->digests->memory);
        }
        if (report->digests->render != NULL) {
            dq_json_str(&json, "render", report->digests->render);
        }
        dq_json_obj_end(&json);
    }

    dq_json_obj_begin(&json, "audio");
    dq_json_bool(&json, "available", report->audio.available);
    dq_json_u32(&json, "channels", report->audio.channels);
    dq_json_u32(&json, "underruns", report->audio.underruns);
    dq_json_u32(&json, "sample_rate", report->audio.sample_rate);
    dq_json_obj_end(&json);

    dq_json_obj_begin(&json, "memory");
    dq_json_u32(&json, "arena_capacity", report->arena_capacity);
    dq_json_u32(&json, "arena_high_water", report->arena_high_water);
    dq_json_u32(&json, "asset_entries", report->asset_entries);
    dq_json_obj_end(&json);

    /* Optional M2 target smoke result. Absent from a normal build, so the M1
     * document keeps its exact bytes. */
    if (report->smoke) {
        const dq_smoke_result *smoke = report->smoke;
        dq_json_obj_begin(&json, "smoke");
        dq_json_str(&json, "state", smoke->state);
        dq_json_u32(&json, "entry", smoke->entry);
        dq_json_u32(&json, "budget", smoke->budget);
        dq_json_u32(&json, "insns", smoke->insns);
        dq_json_u32(&json, "dispatches", smoke->dispatches);
        dq_json_u32(&json, "pushes", smoke->pushes);
        dq_json_u32(&json, "returns", smoke->returns);
        dq_json_u32(&json, "misses", smoke->misses);
        dq_json_u32(&json, "fault", smoke->fault);
        /* The same value as a stable name, so a pasted report says which
         * gap stopped the run without a number lookup. */
        dq_json_str(&json, "fault_str",
                    dq_runtime_fault_str((dq_runtime_fault)smoke->fault));
        dq_json_u32(&json, "fault_pc", smoke->fault_pc);
        dq_json_u32(&json, "fault_addr", smoke->fault_addr);
        dq_json_u32(&json, "r0", smoke->r0);
        dq_json_u32(&json, "r1", smoke->r1);
        dq_json_u32(&json, "r2", smoke->r2);
        dq_json_u32(&json, "r3", smoke->r3);
        dq_json_u32(&json, "r13", smoke->r13);
        dq_json_u32(&json, "r14", smoke->r14);
        dq_json_u32(&json, "r15", smoke->r15);
        dq_json_u32(&json, "cpsr", smoke->cpsr);
        dq_json_u32(&json, "mem_hash", smoke->mem_hash);
        dq_json_obj_end(&json);
    }

    /* Optional interpreted reset entry (M2-128): written only when the boot
     * step actually ran the entry, so a run without an image keeps the
     * previous document's exact bytes. A stop is a result, never a boot. */
    if (report->entry != NULL) {
        const dq_report_entry *entry = report->entry;
        dq_json_obj_begin(&json, "entry");
        dq_json_u32(&json, "pc", entry->pc);
        dq_json_u32(&json, "executed", entry->executed);
        dq_json_str(&json, "fault", entry->fault ? entry->fault : "unknown");
        /* The gate requires `detail` to be a string, so a stop with no
         * refusal class names that absence as "none" rather than omitting
         * the key (an absent key would refuse as `report-entry`). */
        dq_json_str(&json, "detail",
                    entry->detail ? entry->detail : "none");
        dq_json_u32(&json, "fault_pc", entry->fault_pc);
        dq_json_u32(&json, "ime", entry->ime);
        dq_json_obj_end(&json);
    }

    /* Optional frame-loop accounting (CTR-199): written only when a bank was
     * registered, so the no-bank document keeps its exact bytes. */
    if (report->guest != NULL && report->guest->bank != NULL) {
        const dq_report_guest *guest = report->guest;
        dq_json_obj_begin(&json, "guest");
        dq_json_str(&json, "bank", guest->bank);
        /* Where the loop stopped and why: a stall is readable from the report
         * instead of inferred from a host run (CTR-201). */
        dq_json_u32(&json, "pc", guest->pc);
        dq_json_str(&json, "mode", guest->mode != NULL ? guest->mode : "none");
        dq_json_str(&json, "fault",
                    guest->fault != NULL ? guest->fault : "none");
        dq_json_u32(&json, "fault_pc", guest->fault_pc);
        dq_json_u32(&json, "steps", guest->steps);
        dq_json_u32(&json, "executed", guest->executed);
        dq_json_u32(&json, "insns", guest->insns);
        dq_json_u32(&json, "dispatches", guest->dispatches);
        dq_json_u32(&json, "irq", guest->irq_entries);
        dq_json_u32(&json, "slice_us", guest->slice_us);
        dq_json_u32(&json, "uncovered", guest->uncovered);
        /* CTR-308: where the time went, in the same document as the totals. */
        dq_json_u32(&json, "parked_steps", guest->parked_steps);
        dq_json_u32(&json, "wait_steps", guest->wait_steps);
        dq_json_u32(&json, "mem_reads", guest->reads);
        dq_json_u32(&json, "mem_writes", guest->writes);
        /* CTR-323: cost per unit, so a change can be shown to help instead of
         * argued from totals. Derived from the same slice time the report
         * already carries; zero denominators stay zero. */
        const uint32_t mem_ops = guest->reads + guest->writes;
        dq_json_u32(&json, "ns_per_dispatch",
                    guest->dispatches != 0u
                        ? (uint32_t)(((uint64_t)guest->slice_us * 1000u) /
                                     guest->dispatches)
                        : 0u);
        /* CTR-339: MIPS and the wait split, from the same slice. `insns` over
         * `slice_us` is millions of instructions per second; the split is the
         * share of steps that were work, parked or waiting, which the report
         * already counts separately. */
        dq_json_u32(&json, "mips_x1000",
                    guest->slice_us != 0u
                        ? (uint32_t)(((uint64_t)guest->insns * 1000u) /
                                     guest->slice_us)
                        : 0u);
        dq_json_u32(&json, "ns_per_mem_op",
                    mem_ops != 0u ? (uint32_t)(((uint64_t)guest->slice_us * 1000u) /
                                               mem_ops)
                                  : 0u);
        /* Where the last step started, and the three registers that decide
         * delivery, so "no interrupt in 38 million instructions" reads as a
         * reason instead of a mystery (CTR-273). */
        dq_json_u32(&json, "last_pc", guest->last_pc);
        dq_json_u32(&json, "ime", guest->ime);
        dq_json_u32(&json, "ie", guest->ie);
        dq_json_u32(&json, "if", guest->iflag);
        dq_json_u32(&json, "irq_handler", guest->irq_handler);
        dq_json_u32(&json, "i_masked", guest->i_masked);
        /* Which banks actually answered a dispatch (CTR-203). A linked table
         * with 0 hits did not execute, so this array is the proof that both
         * banks ran rather than an inference from missing faults. */
        if (guest->banks != NULL && guest->bank_count > 0u) {
            dq_json_obj_begin(&json, "banks");
            for (uint32_t i = 0; i < guest->bank_count; ++i) {
                if (guest->banks[i].id != NULL) {
                    dq_json_u32(&json, guest->banks[i].id, guest->banks[i].hits);
                }
            }
            dq_json_obj_end(&json);
        }
        dq_json_obj_end(&json);
    }

    /* Start-up outcome of the guest runtime (CTR-245). Written always, so a
     * run with no `guest` section explains itself instead of leaving the
     * document silent about whether init, registration or reset refused. */
    if (report->runtime != NULL) {
        const dq_report_runtime *rt = report->runtime;
        dq_json_obj_begin(&json, "runtime");
        dq_json_str(&json, "init", rt->init != NULL ? rt->init : "unknown");
        dq_json_str(&json, "register_bank",
                    rt->register_bank != NULL ? rt->register_bank : "unknown");
        dq_json_str(&json, "reset", rt->reset != NULL ? rt->reset : "unknown");
        dq_json_bool(&json, "ready", rt->ready);
        dq_json_u32(&json, "banks", rt->banks);
        dq_json_obj_end(&json);
    }

    if (report->card != NULL) {
        dq_json_obj_begin(&json, "card");
        dq_json_bool(&json, "present", report->card->present);
        dq_json_u32(&json, "size", report->card->size);
        dq_json_u32(&json, "reads", report->card->reads);
        dq_json_u32(&json, "refused", report->card->refused);
        dq_json_bool(&json, "attached", report->card->attached);
        dq_json_obj_end(&json);
    }
    if (report->bios9 != NULL) {
        dq_json_obj_begin(&json, "bios9");
        dq_json_bool(&json, "present", report->bios9->present);
        dq_json_u32(&json, "size", report->bios9->size);
        dq_json_u32(&json, "reads", report->bios9->reads);
        dq_json_u32(&json, "refused", report->bios9->refused);
        dq_json_bool(&json, "attached", report->bios9->attached);
        dq_json_obj_end(&json);
    }

    dq_json_obj_begin(&json, "events");
    if (report->diag) {
        for (unsigned code = 0; code < DQ_DIAG_CODE_MAX; code++) {
            const uint32_t count = report->diag->counters[code];
            if (count != 0) {
                dq_json_u32(&json, dq_diag_code_str((dq_diag_code)code), count);
            }
        }
    }
    dq_json_obj_end(&json);

    dq_json_obj_end(&json);
    return dq_json_ok(&json);
}

void dq_report_summary(char *buf, size_t cap, const dq_report *report) {
    if (!buf || cap == 0) {
        return;
    }
    buf[0] = '\0';
    if (!report) {
        return;
    }
    const uint32_t p50 = dq_timing_percentile_us(&report->timing, 50);
    const uint32_t p99 = dq_timing_percentile_us(&report->timing, 99);
    /* uint32_t is unsigned long on ARM EABI newlib, so cast to unsigned for
     * the portable %u format. */
    (void)snprintf(buf, cap, "%s frames=%u p50=%u.%ums p99=%u.%ums misses=%u",
                   report->result ? report->result : "unknown",
                   (unsigned)report->frames, (unsigned)(p50 / 1000u),
                   (unsigned)((p50 % 1000u) / 10u), (unsigned)(p99 / 1000u),
                   (unsigned)((p99 % 1000u) / 10u),
                   (unsigned)report->timing.missed);
}
