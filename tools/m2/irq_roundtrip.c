/* CTR-378: one synthetic IRQ round trip through the production modules.
 *
 * This is the "synthetic verified" gate for the interrupt path: the harness now
 * takes IME/IE/IF from src/core/ds_mmio.c, and this test proves that entry and
 * return through src/core/guest_irq.c restore CPSR, LR and SPSR exactly.
 *
 * It invokes no guest instruction and no emulator: a handler address stands in
 * for the guest's handler word, which is why the result is synthetic and not
 * hardware or gameplay evidence.
 *
 * Build and run:  scripts/check_irq_roundtrip.sh
 */

#include <stdio.h>
#include <string.h>

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/guest_irq.h"

static int failures;

static void check(const char *what, int ok, unsigned got, unsigned want) {
    printf("irq-roundtrip: %s=%s got=0x%08X want=0x%08X\n", what,
           ok ? "PASS" : "FAIL", got, want);
    if (!ok) {
        ++failures;
    }
}

int main(void) {
    dq_ds_io io;
    dq_ds_io_init(&io);

    dq_guest_cpu cpu;
    if (!dq_cpu_init(&cpu)) {
        printf("irq-roundtrip: refuse cpu-init\n");
        return 2;
    }

    const uint32_t interrupted_pc = 0x02001000u;
    const uint32_t handler = 0x02002000u;  /* stands in for the guest's word */
    const uint32_t irq_bank_sp = 0x027E3F00u;

    /* Supervisor mode, IRQ not masked, one instruction in progress. */
    cpu.cpsr = 0x00000013u;  /* SVC (0x13), I (0x80) and F (0x40) clear */
    cpu.r[15] = interrupted_pc;
    cpu.banked_sp[dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ)] = irq_bank_sp;
    const uint32_t original_cpsr = cpu.cpsr;

    /* The registers the harness now shares with production. */
    if (!dq_ds_io_write(&io, 0x04000208u, 2, 1u)) {
        printf("irq-roundtrip: FAIL ime-write-refused\n");
        return 2;
    }
    if (!dq_ds_io_write(&io, 0x04000210u, 4, DQ_GUEST_IF_VBLANK)) {
        printf("irq-roundtrip: FAIL ie-write-refused\n");
        return 2;
    }
    dq_guest_irq_raise(&io.irq, DQ_GUEST_IF_VBLANK);

    uint32_t ime = 0, ie = 0, iflags = 0;
    dq_ds_io_read(&io, 0x04000208u, 2, &ime);
    dq_ds_io_read(&io, 0x04000210u, 4, &ie);
    dq_ds_io_read(&io, 0x04000214u, 4, &iflags);
    check("ime", ime == 1u, ime, 1u);
    check("ie", ie == DQ_GUEST_IF_VBLANK, ie, DQ_GUEST_IF_VBLANK);
    check("if", iflags == DQ_GUEST_IF_VBLANK, iflags, DQ_GUEST_IF_VBLANK);
    check("pending", dq_guest_irq_pending(&io.irq) == DQ_GUEST_IF_VBLANK,
          dq_guest_irq_pending(&io.irq), DQ_GUEST_IF_VBLANK);

    /* Deliver: this is the production entry, not a copy. */
    const dq_guest_irq_entry_result entry =
        dq_guest_irq_enter(&io.irq, &cpu, interrupted_pc, handler);
    check("enter", entry == DQ_GUEST_IRQ_ENTERED, (unsigned)entry, 0u);

    const dq_cpu_bank irq = dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ);
    check("entry-mode", (cpu.cpsr & DQ_CPSR_MODE_MASK) == DQ_CPU_MODE_IRQ,
          cpu.cpsr, DQ_CPU_MODE_IRQ);
    check("entry-masked", (cpu.cpsr & DQ_CPSR_I_BIT) != 0u, cpu.cpsr, 1u);
    check("entry-pc", cpu.r[15] == handler, cpu.r[15], handler);
    check("irq-lr", cpu.banked_lr[irq] == interrupted_pc + 4u,
          cpu.banked_lr[irq], interrupted_pc + 4u);
    check("irq-spsr", cpu.banked_spsr[irq] == original_cpsr,
          cpu.banked_spsr[irq], original_cpsr);
    check("irq-sp", cpu.banked_sp[irq] == irq_bank_sp, cpu.banked_sp[irq],
          irq_bank_sp);

    /* The handler returns: `bx lr` puts PC at LR_irq (the interrupted + 4). */
    cpu.r[15] = cpu.banked_lr[irq];
    const dq_guest_irq_leave_result left = dq_guest_irq_leave(&cpu);
    check("leave", left == DQ_GUEST_IRQ_LEFT, (unsigned)left, 0u);
    check("return-cpsr", cpu.cpsr == original_cpsr, cpu.cpsr, original_cpsr);
    check("return-pc", cpu.r[15] == interrupted_pc + 4u, cpu.r[15],
          interrupted_pc + 4u);

    printf("irq-roundtrip: result=%s failures=%d (synthetic, not hardware)\n",
           failures == 0 ? "PASS" : "FAIL", failures);
    return failures == 0 ? 0 : 1;
}
