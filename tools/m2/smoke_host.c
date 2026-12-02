/* Host twin of the target smoke run.
 *
 * Same glue (src/m2/smoke_bank.c), same synthetic fixture, same guest bus
 * implementation, different CPU. Its digest is the value the device report is
 * expected to reproduce; build and run it with scripts/check_m2_smoke.sh.
 */
#include "dqix3ds/smoke.h"

#include <stdio.h>

int main(void) {
    dq_smoke_result result;
    const bool ran = dq_smoke_run(&result);
    if (!ran) {
        printf("state=%s\n", result.state ? result.state : "none");
        return 2;
    }
    printf(
        "state=%s entry=0x%08X budget=%u insns=%u dispatches=%u pushes=%u "
        "returns=%u misses=%u fault=%u fault_pc=0x%08X fault_addr=0x%08X "
        "r0=0x%08X r1=0x%08X r2=0x%08X r3=0x%08X r13=0x%08X r14=0x%08X "
        "r15=0x%08X cpsr=0x%08X mem_hash=0x%08X\n",
        result.state, (unsigned)result.entry, (unsigned)result.budget,
        (unsigned)result.insns, (unsigned)result.dispatches,
        (unsigned)result.pushes, (unsigned)result.returns,
        (unsigned)result.misses, (unsigned)result.fault,
        (unsigned)result.fault_pc, (unsigned)result.fault_addr,
        (unsigned)result.r0, (unsigned)result.r1, (unsigned)result.r2,
        (unsigned)result.r3, (unsigned)result.r13, (unsigned)result.r14,
        (unsigned)result.r15, (unsigned)result.cpsr,
        (unsigned)result.mem_hash);
    return 0;
}
