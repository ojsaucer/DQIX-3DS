/* DQ-CPU-ABI-1 verification against the real generated-code type.
 *
 * This translation unit is compiled only when the ndsrecomp reference checkout
 * is present (see scripts/check_cpu_abi.sh). It never runs game code and needs
 * no ROM: it includes `runtime_arm.h` — the header an emitted bank includes —
 * asserts layout identity, and exits 0.
 *
 * The script compiles it twice: once with the include set the CTR-016 gate uses
 * to build generated banks, and once with the NDS profile directory ahead of
 * the common one, so a profile-specific types header would be the one checked.
 */
#include "runtime_arm.h"

#include "dqix3ds/cpu_abi.h"

DQ_CPU_ABI_ASSERT(ArmCpuState);

int main(void) {
    /* Runtime cross-check of the same facts, so a broken toolchain that accepts
     * the asserts still fails loudly. */
    if (sizeof(ArmCpuState) != DQ_CPU_ABI_BYTES) {
        return 1;
    }
    if (offsetof(ArmCpuState, R) != 0u) {
        return 2;
    }
    if (offsetof(ArmCpuState, r8_12_fiq) != 0xA0u) {
        return 3;
    }
    return 0;
}
