/* Benchmark report assembly (dqix3ds-report.json).
 *
 * The report is written by the console, on the SD card, with no manual timing
 * and no ROM/save/credential content (AGENTS.md section 5, owner packet).
 */
#ifndef DQIX3DS_REPORT_H
#define DQIX3DS_REPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/diag.h"
#include "dqix3ds/report_digest.h"
#include "dqix3ds/smoke.h"
#include "dqix3ds/timing.h"

typedef struct dq_device_info {
    const char *model;          /* "new3ds", "old3ds", "new2ds", "2ds", "unknown" */
    const char *launch;         /* "3dsx", "cia", "unknown" */
    bool is_new3ds;
    bool stereo;
    bool speedup_requested;
    bool speedup_enabled;       /* measured work-rate gain, not tick rate */
    bool dsp_available;
    uint32_t app_mem_kb;
    uint32_t app_mem_free_kb;
    uint32_t linear_free_kb;
    uint32_t ticks_per_ms;      /* measured system tick rate (~268 MHz) */
    uint32_t cpu_mhz_nominal;   /* 804 only if the work-rate check passed */
    const char *display_mode;   /* "dual-native", "top-only" */
} dq_device_info;

typedef struct dq_audio_stats {
    bool available;
    uint32_t channels;
    uint32_t underruns;
    uint32_t sample_rate;
} dq_audio_stats;

/* Optional: the interpreted reset entry's first stop (M2-128). It is filled
 * only when the boot step actually ran the entry on the owner's decoded ARM9
 * image; NULL otherwise, so a run that did not attempt it keeps the previous
 * document's exact bytes. It is a stop, not a boot, and never hardware
 * evidence. */
typedef struct dq_report_entry {
    uint32_t pc;         /* the entry PC that was attempted */
    uint32_t executed;   /* guest instructions executed before the stop */
    const char *fault;   /* dq_runtime_fault_str of the stop, e.g. "unimplemented" */
    const char *detail;  /* refusal class (e.g. "coprocessor"), or NULL;
                          * a NULL is written as "none", because the gate
                          * requires the key to be a string */
    uint32_t fault_pc;   /* PC of the stop */
    uint32_t ime;        /* DS IME bit after the run (0 or 1) */
} dq_report_entry;

/* Optional: what the frame loop did with the registered bank (CTR-199). It is
 * filled only when a bank was registered, so a no-bank build's document keeps
 * its exact bytes. `executed` counts steps that ran a banked slice, so a run
 * that only advanced timers cannot read as execution; `bank` is the runtime's
 * own descriptor id, never a copy made by the caller. */
/* One registered bank and how many dispatches it answered (CTR-203). A bank
 * with 0 hits never resolved a target in this run, so the array proves which
 * banks actually executed rather than assuming every linked table ran. */
typedef struct dq_report_bank {
    const char *id;   /* registered descriptor id, never a caller's copy */
    uint32_t hits;    /* dispatches this bank answered */
} dq_report_bank;

typedef struct dq_report_guest {
    const char *bank;   /* registered bank id, or NULL when none is linked */
    uint32_t pc;        /* guest PC the loop last stopped on */
    const char *mode;   /* "arm" or "thumb" at that PC */
    const char *fault;  /* runtime fault name, "none" when the loop is clean */
    uint32_t fault_pc;  /* address of that fault, 0 when none */
    uint32_t steps;     /* frame steps that called the runtime */
    uint32_t executed;  /* steps that ran a banked slice */
    uint32_t insns;     /* guest instructions those slices retired */
    /* Dispatches the runtime resolved (one per block entry). Together with
     * `insns` it gives instructions per entry, which says how often the bank
     * lookup is paid per guest instruction (CTR-203). */
    uint32_t dispatches;
    uint32_t irq_entries;
    uint32_t slice_us;  /* wall time the loop spent inside bank slices */
    /* Steps that found the guest PC in no bank, so nothing ran. A run that
     * stops after a few slices shows this climbing instead of looking idle
     * (CTR-271). */
    uint32_t uncovered;
    /* CTR-308: the four buckets of the measured cost. `parked_steps` and
     * `wait_steps` are steps that only advanced time, so they separate the
     * poll from the useful work; `reads` and `writes` are guest bus accesses.
     * Optional: all zero keeps the document byte-identical to an older run. */
    uint32_t parked_steps;
    uint32_t wait_steps;
    uint32_t reads;
    uint32_t writes;
    /* Where the last step started: the `pc` above is where it ended, and in a
     * long run the two differ (CTR-273). */
    uint32_t last_pc;
    /* Why an interrupt was or was not delivered, read at report time: the
     * guest's IME, IE, IF, handler pointer and CPSR.I (CTR-273). */
    uint32_t ime;
    uint32_t ie;
    uint32_t iflag;
    uint32_t irq_handler;
    uint32_t i_masked;
    /* Optional: every registered bank and its hit count, in registration
     * order. NULL keeps the document byte-identical to a one-bank run that
     * did not ask for the array. */
    const dq_report_bank *banks;
    uint32_t bank_count;
} dq_report_guest;

/* A read-only image window the run served reads from (CTR-206/207): the card at
 * 0x08000000 or the ARM9 BIOS at 0xFFFF0000. `present` is whether an image was
 * actually open when the guest ran, so a stall on a DMA or a BIOS read can be
 * told apart from a stall on something else without guessing. */
typedef struct dq_report_rom {
    bool present;
    uint32_t size;
    uint32_t reads;
    uint32_t refused;
    /* Whether the window is actually on the bus (CTR-248). A present image the
     * bus refused used to be indistinguishable from one that never attached. */
    bool attached;
} dq_report_rom;

/* Why the guest runtime did or did not start (CTR-245). Every console run
 * carries this object: on the build 08bf2e0 run the report simply had no
 * `guest`, `smoke` or `entry` section, so the document could not say which
 * call refused. `init` names the init step that failed (or "ok"), and the
 * other two distinguish "never attempted" from "attempted and refused". */
typedef struct dq_report_runtime {
    const char *init;           /* "ok" or the failing step, e.g. "ds-io" */
    const char *register_bank;  /* "ok", "failed" or "skipped" */
    const char *reset;          /* "ok", "failed" or "skipped" */
    bool ready;                 /* dq_game_runtime_is_ready() after start-up */
    uint32_t banks;             /* registered banks the runtime holds */
} dq_report_runtime;

typedef struct dq_report {
    const char *test_id;
    const char *workload;
    /* "pass", "fail", "incomplete", or "measurement" when no frame was
     * drawn, so the on-time ratio could not be measured (CTR-279). */
    const char *result;
    uint32_t frames;
    uint32_t sim_steps;
    uint32_t dropped_steps;
    dq_device_info device;
    dq_timing timing;
    dq_audio_stats audio;
    uint32_t arena_high_water;
    uint32_t arena_capacity;
    uint32_t asset_entries;
    /* Optional: emitted only when a generated bank was linked and run, so a
     * normal build's document is byte-identical to the M1 schema. */
    const dq_smoke_result *smoke;
    const dq_diag *diag;
    /* Optional state digests for the first-town differential gate. NULL, or a
     * struct with every member NULL, keeps the document byte-identical to a run
     * that computed no digest; a computed digest is emitted as its own key. */
    const dq_report_digests *digests;
    /* Optional: only when `run_reset_entry()` actually ran the entry. */
    const dq_report_entry *entry;
    /* Optional: only when a bank was registered for the frame loop. */
    const dq_report_guest *guest;
    /* Optional: omitted when the run never looked for that image. */
    const dq_report_rom *card;
    const dq_report_rom *bios9;
    /* Always filled by the console: the runtime's start-up outcome, so a
     * document with no `guest` section still names its cause. */
    const dq_report_runtime *runtime;
    /* Optional: a check that this run could not apply, with its reason. NULL
     * keeps the document byte-identical to a run that applied every check. */
    const char *skipped;
} dq_report;

/* Writes a complete JSON document. Returns false when the buffer was too small
 * (the document is then truncated but still NUL-terminated). */
bool dq_report_write(char *buf, size_t cap, const dq_report *report);

/* Human-readable one-line summary for the boot console, e.g.
 * "PASS frames=600 p50=16.6ms p99=16.9ms misses=1". */
void dq_report_summary(char *buf, size_t cap, const dq_report *report);

#endif /* DQIX3DS_REPORT_H */
