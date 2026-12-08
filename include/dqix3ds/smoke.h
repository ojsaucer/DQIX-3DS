/* M2 target smoke test: run one generated bank entry on the device.
 *
 * This header is libctru-free and mentions no generated types, so both the
 * application and the host twin (tools/m2/smoke_host.c) can include it. The
 * implementation in `src/m2/smoke_bank.c` is compiled only when a generated
 * bank is linked (`make SMOKE_BANK=...`); otherwise `src/ctr/smoke.c` reports
 * "not-built" and the normal build is unchanged.
 *
 * The run uses a synthetic fixture written into guest RAM and nothing from the
 * ROM or the SD card, so the host twin and the device are expected to produce
 * the same digest. That equality is the point of the test: it is the first
 * time recompiled guest code executes on ARM11.
 */
#ifndef DQIX3DS_SMOKE_H
#define DQIX3DS_SMOKE_H

#include <stdbool.h>
#include <stdint.h>

/* The startup's own non-RAM return marker (docs/re/ARM9_ENTRY.md, the tail
 * `lr` at 0x02000918). A return to it becomes an explicit stop request in the
 * smoke driver: it is never dispatched and never treated as a guest address.
 * This is not the harness's 0xDEADBEEF sentinel, which stays host-only. */
#define DQ_SMOKE_RETURN_PC 0xFFFF0000u

typedef struct dq_smoke_result {
    const char *state;   /* "returned", "budget", "fault-bus", "fault-dispatch",
                          * "fault-stack", "fault-other", "not-built" */
    uint32_t entry;
    uint32_t budget;
    uint32_t insns;      /* guest instructions the generated code counted */
    uint32_t dispatches;
    uint32_t pushes;
    uint32_t returns;
    uint32_t misses;
    uint32_t fault;      /* dq_runtime_fault value at the stop */
    uint32_t fault_pc;
    uint32_t fault_addr;
    uint32_t r0;
    uint32_t r1;
    uint32_t r2;
    uint32_t r3;
    uint32_t r13;
    uint32_t r14;
    uint32_t r15;
    uint32_t cpsr;
    uint32_t mem_hash;   /* FNV-1a over every 16th 32-bit word of the window */
} dq_smoke_result;

/* Fills `out` and returns true when a bank is linked and the run happened.
 * Returns false with state "not-built" when no bank is linked, and with
 * "already-run" for a second call in one process (guest RAM is only
 * zero-filled once, so a repeat would not be the same fixture). */
bool dq_smoke_run(dq_smoke_result *out);

/* Registers the linked bank with the shared runtime and leaves it there, so the
 * frame loop's `dq_game_runtime_step` can execute guest code between frames.
 * Separate from the run because the registry stores the descriptor's address,
 * not a copy: the bank has to outlive the call that registers it.
 *
 * Returns false when this build links no bank, so a caller can say "none"
 * instead of reporting a loop that executes nothing. Replaces an already
 * registered bank of the same id, so it is safe to call after a re-init. */
bool dq_smoke_bank_register(void);

#ifdef DQ_SMOKE_BANK
/* Implemented by src/m2/smoke_bank.c when the smoke build links a bank. */
bool dq_smoke_bank_run(dq_smoke_result *out);
#endif

#endif /* DQIX3DS_SMOKE_H */
