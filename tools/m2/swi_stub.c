/* The differential runner's BIOS boundary (CTR-318, CTR-382, CTR-383).
 *
 * The emitted bank calls `runtime_swi` where the guest raises a SWI. Until
 * CTR-382 this file did nothing and counted the call, so a SWI was a no-op on
 * the bank side while the reference followed a BIOS vector away: two different
 * machines were being compared.
 *
 * CTR-383: the service must read and write the same memory the generated code
 * sees. The guest stack is in DTCM (0x027E0000), and the plain 4 MiB bus does
 * not carry the TCM windows, so a CpuSet that copied from the stack failed with
 * a bus fault at the source address. The service now goes through
 * `dq_m2_swi_service` in `tools/m2/diff.cpp`, which is implemented over the
 * harness's own memory path (TCM, I/O and main RAM).
 */
#include <stdint.h>

#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_cpu.h"

/* Implemented in tools/m2/diff.cpp. Returns 1 when the service ran. */
int dq_m2_swi_service(uint32_t number);

static uint32_t g_swi_calls;
static uint32_t g_swi_last_imm;
static uint32_t g_swi_handled;
static uint32_t g_swi_unmodelled;

void runtime_swi(uint32_t swi_imm) {
    g_swi_calls++;
    g_swi_last_imm = swi_imm & 0xFFu;
    if (dq_m2_swi_service(swi_imm)) {
        ++g_swi_handled;
        return;
    }
    g_swi_unmodelled = swi_imm & 0xFFu;
    dq_runtime *r = dq_runtime_active();
    dq_guest_cpu *cpu = dq_runtime_active_cpu();
    if (r != NULL && cpu != NULL) {
        const uint32_t width = (cpu->cpsr & DQ_CPSR_T_BIT) ? 2u : 4u;
        dq_runtime_note_unimplemented(r, (cpu->r[15] & ~1u) - width);
    }
}

/* A privileged-mode LDM or LDR that writes PC restores CPSR from SPSR. The
 * generated bank calls this. No emitted bank held such a return until the
 * full-image sweep (CTR-388), which is why the harness never needed it. The
 * public CPU API does the bank switch, so this is the same transition as any
 * other mode change and not a private copy of it. */
void runtime_restore_cpsr_from_spsr(void) {
    dq_guest_cpu *cpu = dq_runtime_active_cpu();
    if (cpu == NULL) {
        return;
    }
    const dq_cpu_mode mode = (dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK);
    if (mode == DQ_CPU_MODE_USER || mode == DQ_CPU_MODE_SYSTEM) {
        return; /* these modes have no SPSR */
    }
    uint32_t spsr = 0;
    if (!dq_cpu_get_spsr(cpu, mode, &spsr)) {
        return;
    }
    dq_cpu_set_cpsr(cpu, spsr);
}

uint32_t dq_m2_swi_calls(void) { return g_swi_calls; }
uint32_t dq_m2_swi_last_imm(void) { return g_swi_last_imm; }
uint32_t dq_m2_swi_handled(void) { return g_swi_handled; }
uint32_t dq_m2_swi_unmodelled(void) { return g_swi_unmodelled; }
