/* The differential runner's BIOS boundary (CTR-318).
 *
 * The emitted bank calls `runtime_swi` where the guest raises a SWI. The
 * reference interpreter handles SWIs with its own model, so executing a real
 * BIOS service on one side only would compare two different machines. This stub
 * therefore does nothing and counts the call, and the runner reports the count:
 * a script whose steps hit a SWI says so instead of quietly comparing a
 * half-executed instruction.
 */
#include <stdint.h>

static uint32_t g_swi_calls;
static uint32_t g_swi_last_imm;

void runtime_swi(uint32_t swi_imm) {
    g_swi_calls++;
    g_swi_last_imm = swi_imm & 0xFFu;
}

uint32_t dq_m2_swi_calls(void) { return g_swi_calls; }
uint32_t dq_m2_swi_last_imm(void) { return g_swi_last_imm; }
