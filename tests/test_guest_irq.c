/* Guest timer and interrupt delivery tests.
 *
 * The contract under test is docs/re/M2_IRQ_AUDIT.md's missing source and
 * delivery layer: a started timer counts at its prescaler, an overflow raises
 * its IF bit exactly once when IRQ-on-overflow is set, IE and IME gate the
 * request, a write of 1 to IF acknowledges, and one step over two overflowing
 * timers reports them in a fixed order. The cascade mode and the exception
 * entry are named as deferred in the header and are asserted as such, not
 * approximated.
 */
#include "harness.h"

#include "dqix3ds/guest_irq.h"

#include <stdint.h>

TEST_CASE(test_guest_irq_entry_builds_the_exception_state) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));
    cpu.cpsr = 0x1Fu; /* System mode, I clear */
    cpu.r[13] = 0x027E1000u;
    cpu.r[14] = 0x02000FF0u; /* the caller's LR must survive in its bank */
    /* The firmware-supplied IRQ stack: both the BIOS entry and the guest's
     * trampoline push before doing anything else (CTR-210). */
    cpu.banked_sp[DQ_CPU_BANK_IRQ] = 0x027E3F00u;

    irq.ime = 1u;
    irq.ie = DQ_GUEST_IF_TIMER0;
    irq.iflags = DQ_GUEST_IF_TIMER0;

    CHECK_EQ_STR(dq_guest_irq_entry_name(DQ_GUEST_IRQ_MASKED_IE), "masked-ie");
    CHECK_EQ_INT(dq_guest_irq_enter(&irq, &cpu, 0x02001000u, 0x01FF8000u),
                 DQ_GUEST_IRQ_ENTERED);
    CHECK_EQ_INT(cpu.cpsr & DQ_CPSR_MODE_MASK, DQ_CPU_MODE_IRQ);
    CHECK(cpu.cpsr & DQ_CPSR_I_BIT);
    CHECK((cpu.cpsr & DQ_CPSR_T_BIT) == 0u);
    CHECK_EQ_INT(cpu.r[15], 0x01FF8000u);

    uint32_t spsr = 0;
    CHECK(dq_cpu_get_spsr(&cpu, DQ_CPU_MODE_IRQ, &spsr));
    CHECK_EQ_INT(spsr, 0x1Fu);
    CHECK_EQ_INT(cpu.r[14], 0x02001004u);
    /* IF is the dispatcher's to acknowledge: entry leaves it pending. */
    CHECK_EQ_INT(dq_guest_irq_read_if(&irq), DQ_GUEST_IF_TIMER0);

    /* Returning to the caller's mode restores its own LR/SP bank. */
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_SYSTEM));
    CHECK_EQ_INT(cpu.r[14], 0x02000FF0u);
    CHECK_EQ_INT(cpu.r[13], 0x027E1000u);
}

/* CTR-215: the return half. Entry stores LR_irq = interrupted + 4, so the
 * guest's trampoline returning there is the BIOS stub's cue: CPSR comes from
 * SPSR_irq and R13/R14 from the interrupted bank. */
TEST_CASE(test_guest_irq_leave_restores_the_interrupted_state) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));
    cpu.cpsr = 0x1Fu; /* System mode, I clear */
    cpu.r[13] = 0x027E1000u;
    cpu.r[14] = 0x02000FF0u;
    cpu.banked_sp[DQ_CPU_BANK_IRQ] = 0x027E3F00u;

    irq.ime = 1u;
    irq.ie = DQ_GUEST_IF_TIMER0;
    irq.iflags = DQ_GUEST_IF_TIMER0;
    CHECK_EQ_INT(dq_guest_irq_enter(&irq, &cpu, 0x02001000u, 0x01FF8000u),
                 DQ_GUEST_IRQ_ENTERED);

    /* Still inside the handler: nothing to restore yet. */
    CHECK_EQ_INT(dq_guest_irq_leave(&cpu), DQ_GUEST_IRQ_LEAVE_NOT_DUE);
    CHECK_EQ_INT(cpu.cpsr & DQ_CPSR_MODE_MASK, DQ_CPU_MODE_IRQ);
    CHECK_EQ_INT(cpu.r[13], 0x027E3F00u);

    /* The trampoline returns to LR_irq: the stub's moment. */
    cpu.r[15] = 0x02001004u;
    CHECK_EQ_INT(dq_guest_irq_leave(&cpu), DQ_GUEST_IRQ_LEFT);
    CHECK_EQ_INT(cpu.cpsr, 0x1Fu);
    CHECK_EQ_INT(cpu.r[13], 0x027E1000u);
    CHECK_EQ_INT(cpu.r[14], 0x02000FF0u);
    CHECK_EQ_INT(cpu.r[15], 0x02001004u);
    CHECK_EQ_STR(dq_guest_irq_leave_name(DQ_GUEST_IRQ_LEFT), "left");
    CHECK_EQ_STR(dq_guest_irq_leave_name(DQ_GUEST_IRQ_LEAVE_NOT_DUE),
                 "not-due");

    /* The interrupted bank stays live: a second visit is not a return. */
    CHECK_EQ_INT(dq_guest_irq_leave(&cpu), DQ_GUEST_IRQ_LEAVE_NOT_DUE);
}

TEST_CASE(test_guest_irq_entry_is_masked) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));
    cpu.cpsr = 0x1Fu;

    irq.ime = 1u;
    irq.ie = DQ_GUEST_IF_TIMER0;
    irq.iflags = DQ_GUEST_IF_TIMER0;

    /* CPSR I set. */
    cpu.cpsr = 0x1Fu | DQ_CPSR_I_BIT;
    CHECK_EQ_INT(dq_guest_irq_enter(&irq, &cpu, 0x02001000u, 0x01FF8000u),
                 DQ_GUEST_IRQ_MASKED_CPSR_I);
    CHECK_EQ_INT(cpu.cpsr & DQ_CPSR_MODE_MASK, 0x1Fu);
    CHECK_EQ_INT(cpu.r[15], 0u);

    /* IME clear. */
    cpu.cpsr = 0x1Fu;
    irq.ime = 0u;
    CHECK_EQ_INT(dq_guest_irq_enter(&irq, &cpu, 0x02001000u, 0x01FF8000u),
                 DQ_GUEST_IRQ_MASKED_IME);
    CHECK_EQ_INT(cpu.r[15], 0u);

    /* IE and IF do not intersect. */
    irq.ime = 1u;
    irq.ie = DQ_GUEST_IF_TIMER1;
    CHECK_EQ_INT(dq_guest_irq_enter(&irq, &cpu, 0x02001000u, 0x01FF8000u),
                 DQ_GUEST_IRQ_MASKED_IE);
    CHECK_EQ_INT(cpu.r[15], 0u);

    /* The guest has not installed a trampoline address. */
    irq.ie = DQ_GUEST_IF_TIMER0;
    CHECK_EQ_INT(dq_guest_irq_enter(&irq, &cpu, 0x02001000u, 0u),
                 DQ_GUEST_IRQ_REFUSED_NO_HANDLER);
    CHECK_EQ_INT(cpu.cpsr & DQ_CPSR_MODE_MASK, 0x1Fu);

    /* No IRQ stack yet: the handler's first push would go to 0xFFFFFFFC, so the
     * entry is refused with a name instead of corrupting memory (CTR-210). */
    cpu.banked_sp[DQ_CPU_BANK_IRQ] = 0u;
    CHECK_EQ_INT(dq_guest_irq_enter(&irq, &cpu, 0x02001000u, 0x01FF8000u),
                 DQ_GUEST_IRQ_REFUSED_NO_STACK);
    CHECK_EQ_STR(dq_guest_irq_entry_name(DQ_GUEST_IRQ_REFUSED_NO_STACK),
                 "no-irq-stack");
    CHECK_EQ_INT(cpu.cpsr & DQ_CPSR_MODE_MASK, 0x1Fu);
    CHECK_EQ_INT(cpu.r[15], 0u);
    cpu.banked_sp[DQ_CPU_BANK_IRQ] = 0x027E3F00u;

    /* No CPU / no model. */
    CHECK_EQ_INT(dq_guest_irq_enter(&irq, NULL, 0x02001000u, 0x01FF8000u),
                 DQ_GUEST_IRQ_REFUSED_STATE);
    CHECK_EQ_INT(dq_guest_irq_enter(NULL, &cpu, 0x02001000u, 0x01FF8000u),
                 DQ_GUEST_IRQ_REFUSED_STATE);
    CHECK_EQ_INT(DQ_GUEST_IRQ_HANDLER_PTR, 0x027E3FFCu);
}

TEST_CASE(test_guest_irq_deliverable_rule) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    irq.ime = 1u;
    irq.ie = DQ_GUEST_IF_TIMER0;
    irq.iflags = DQ_GUEST_IF_TIMER0;
    /* Deliverable in SVC with I clear. */
    CHECK(dq_guest_irq_deliverable(&irq, (uint32_t)DQ_CPU_MODE_SUPERVISOR));
    /* Masked by CPSR.I. */
    CHECK(!dq_guest_irq_deliverable(&irq, (uint32_t)DQ_CPU_MODE_SUPERVISOR |
                                              DQ_CPSR_I_BIT));
    /* Already in IRQ mode: a second exception would abandon the first. */
    CHECK(!dq_guest_irq_deliverable(&irq, (uint32_t)DQ_CPU_MODE_IRQ));
    /* Nothing pending. */
    irq.iflags = 0u;
    CHECK(!dq_guest_irq_deliverable(&irq, (uint32_t)DQ_CPU_MODE_SYSTEM));
    /* IME gates the whole thing. */
    irq.iflags = DQ_GUEST_IF_TIMER0;
    irq.ime = 0u;
    CHECK(!dq_guest_irq_deliverable(&irq, (uint32_t)DQ_CPU_MODE_SYSTEM));
    CHECK(!dq_guest_irq_deliverable(NULL, (uint32_t)DQ_CPU_MODE_SYSTEM));
}

TEST_CASE(test_guest_irq_stack_from_constants) {
    /* The USA image's DTCM base, and the crt0's own operands (CTR-211). */
    CHECK_EQ_INT(dq_guest_irq_stack_from_constants(0x027E0000u), 0x027E3F7Cu);
    CHECK_EQ_INT(dq_guest_irq_stack_from_constants(0u), 0u);
    /* 0x027E0008 -> 0x027E3F84, bit 2 set: no align step, like the real base. */
    CHECK_EQ_INT(dq_guest_irq_stack_from_constants(0x027E0008u), 0x027E3F84u);
    /* 0x027E0004 -> 0x027E3F80, bit 2 clear: the align step subtracts 4. */
    CHECK_EQ_INT(dq_guest_irq_stack_from_constants(0x027E0004u), 0x027E3F7Cu);
    CHECK_EQ_INT(DQ_GUEST_IRQ_STACK_CONST_PTR, 0x02000930u);
}

TEST_CASE(test_guest_irq_reset_values) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    CHECK_EQ_INT(dq_guest_irq_read_if(&irq), 0u);
    CHECK_EQ_INT(dq_guest_irq_pending(&irq), 0u);
    CHECK_EQ_INT(dq_guest_irq_next(&irq), 0u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 0u);
    CHECK_EQ_INT(irq.ime, 0u);
    CHECK_EQ_INT(irq.ie, 0u);
    CHECK_EQ_INT(DQ_GUEST_IRQ_VECTOR, 0x18u);
    CHECK_EQ_INT(DQ_GUEST_IRQ_ENTRY_CPSR & 0x1Fu, 0x12u); /* IRQ mode */
    CHECK_EQ_INT(DQ_GUEST_IRQ_ENTRY_CPSR & 0x80u, 0x80u); /* I set on entry */
}

TEST_CASE(test_guest_timer_start_edge_loads_reload) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_timer_set_reload(&irq, 0, 0x1000u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 0u); /* write alone: no load */

    dq_guest_timer_set_control(&irq, 0, DQ_TIMER_START);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 0x1000u);

    /* A second start write while already started is not a start edge. */
    irq.timers[0].counter = 0x1001u;
    dq_guest_timer_set_control(&irq, 0, DQ_TIMER_START);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 0x1001u);

    dq_guest_timer_set_control(&irq, 0, 0);
    dq_guest_timer_set_control(&irq, 0, DQ_TIMER_START);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 0x1000u);
}

TEST_CASE(test_guest_timer_prescaler) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_timer_set_reload(&irq, 0, 0u);
    /* Prescaler selection 1 = F/64. */
    dq_guest_timer_set_control(&irq, 0, (uint16_t)(DQ_TIMER_START | 1u));

    dq_guest_irq_advance(&irq, 63u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 0u);
    dq_guest_irq_advance(&irq, 1u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 1u);

    /* Phase carries across steps: 64 more cycles is one more tick. */
    dq_guest_irq_advance(&irq, 64u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 2u);

    /* F/1024 ticks once per 1024 cycles. */
    dq_guest_irq_init(&irq);
    dq_guest_timer_set_reload(&irq, 1, 0u);
    dq_guest_timer_set_control(&irq, 1, (uint16_t)(DQ_TIMER_START | 3u));
    dq_guest_irq_advance(&irq, 1023u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 1), 0u);
    dq_guest_irq_advance(&irq, 1u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 1), 1u);
}

TEST_CASE(test_guest_timer_overflow_raises_one_request) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_irq_write_ie(&irq, DQ_GUEST_IF_TIMER0);
    dq_guest_irq_write_ime(&irq, 1u);
    dq_guest_timer_set_reload(&irq, 0, 0xFFFFu);
    dq_guest_timer_set_control(&irq, 0,
                               (uint16_t)(DQ_TIMER_START | DQ_TIMER_IRQ));

    dq_guest_irq_advance(&irq, 1u);
    CHECK_EQ_INT(dq_guest_irq_read_if(&irq), DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(dq_guest_irq_pending(&irq), DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(irq.overflows, 1u);

    /* The flag is a bit, not a count: a second overflow in the same step
     * leaves one request, but the diagnostic counts both. */
    dq_guest_irq_advance(&irq, 1u);
    CHECK_EQ_INT(dq_guest_irq_read_if(&irq), DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(irq.overflows, 2u);
}

TEST_CASE(test_guest_timer_ie_gates_the_request) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_irq_write_ime(&irq, 1u);
    dq_guest_timer_set_reload(&irq, 0, 0xFFFFu);
    dq_guest_timer_set_control(&irq, 0,
                               (uint16_t)(DQ_TIMER_START | DQ_TIMER_IRQ));
    dq_guest_irq_advance(&irq, 1u);

    CHECK_EQ_INT(dq_guest_irq_read_if(&irq), DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(dq_guest_irq_pending(&irq), 0u); /* IE is clear */

    dq_guest_irq_write_ie(&irq, DQ_GUEST_IF_TIMER1); /* wrong bit */
    CHECK_EQ_INT(dq_guest_irq_pending(&irq), 0u);
    dq_guest_irq_write_ie(&irq, DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(dq_guest_irq_pending(&irq), DQ_GUEST_IF_TIMER0);
}

TEST_CASE(test_guest_irq_ime_gates_and_cpsr_i_blocks_delivery) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_irq_write_ie(&irq, DQ_GUEST_IF_TIMER0);
    dq_guest_timer_set_reload(&irq, 0, 0xFFFFu);
    dq_guest_timer_set_control(&irq, 0,
                               (uint16_t)(DQ_TIMER_START | DQ_TIMER_IRQ));
    dq_guest_irq_advance(&irq, 1u);

    /* IME clear: no request even with IE and IF set. */
    CHECK_EQ_INT(dq_guest_irq_pending(&irq), 0u);
    CHECK_EQ_INT(dq_guest_irq_step(&irq, 0u, false).deliverable, 0);

    dq_guest_irq_write_ime(&irq, 0xFFFFFFFFu); /* only bit 0 is kept */
    CHECK_EQ_INT(irq.ime, 1u);
    CHECK_EQ_INT(dq_guest_irq_pending(&irq), DQ_GUEST_IF_TIMER0);

    /* The source is pending, but CPSR.I masks delivery. */
    const dq_guest_irq_step_info masked = dq_guest_irq_step(&irq, 0u, true);
    CHECK_EQ_INT(masked.pending, DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(masked.source, DQ_GUEST_IF_TIMER0);
    CHECK(!masked.deliverable);

    const dq_guest_irq_step_info unmasked = dq_guest_irq_step(&irq, 0u, false);
    CHECK(unmasked.deliverable);
    CHECK_EQ_INT(unmasked.source, DQ_GUEST_IF_TIMER0);
}

TEST_CASE(test_guest_irq_acknowledge_is_write_one_to_clear) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_irq_write_ie(&irq, DQ_GUEST_IF_TIMER0 | DQ_GUEST_IF_TIMER1);
    dq_guest_irq_write_ime(&irq, 1u);
    irq.iflags = DQ_GUEST_IF_TIMER0 | DQ_GUEST_IF_TIMER1;

    /* A zero bit leaves its flag alone. */
    dq_guest_irq_acknowledge(&irq, DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(dq_guest_irq_read_if(&irq), DQ_GUEST_IF_TIMER1);
    dq_guest_irq_acknowledge(&irq, 0u);
    CHECK_EQ_INT(dq_guest_irq_read_if(&irq), DQ_GUEST_IF_TIMER1);
    dq_guest_irq_acknowledge(&irq, 0xFFFFFFFFu);
    CHECK_EQ_INT(dq_guest_irq_read_if(&irq), 0u);
    CHECK_EQ_INT(dq_guest_irq_pending(&irq), 0u);
}

TEST_CASE(test_guest_irq_two_timers_are_deterministic) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_irq_write_ime(&irq, 1u);
    dq_guest_irq_write_ie(&irq, DQ_GUEST_IF_TIMER0 | DQ_GUEST_IF_TIMER1);
    for (unsigned i = 0; i < 2u; i++) {
        dq_guest_timer_set_reload(&irq, i, 0xFFFFu);
        dq_guest_timer_set_control(&irq, i,
                                   (uint16_t)(DQ_TIMER_START | DQ_TIMER_IRQ));
    }

    const dq_guest_irq_step_info step = dq_guest_irq_step(&irq, 1u, false);
    CHECK_EQ_INT(step.pending, DQ_GUEST_IF_TIMER0 | DQ_GUEST_IF_TIMER1);
    /* Lowest bit first, and the same answer on a repeat step. */
    CHECK_EQ_INT(step.source, DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(dq_guest_irq_next(&irq), DQ_GUEST_IF_TIMER0);
    CHECK(step.deliverable);

    /* Acknowledging the first leaves the second as the next source. */
    dq_guest_irq_acknowledge(&irq, step.source);
    CHECK_EQ_INT(dq_guest_irq_next(&irq), DQ_GUEST_IF_TIMER1);
}

TEST_CASE(test_guest_timer_reload_wraps_arithmetic) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    /* reload 0: a 16-bit wrap to 0 and a carry of 2 counts. */
    dq_guest_timer_set_reload(&irq, 0, 0u);
    dq_guest_timer_set_control(&irq, 0, DQ_TIMER_START);
    irq.timers[0].counter = 0xFFFEu;
    dq_guest_irq_advance(&irq, 4u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 2u);
    CHECK_EQ_INT(irq.overflows, 1u);

    /* reload 0xFFFE: period 2, so four increments wrap twice and land back on
     * the reload value. */
    dq_guest_irq_init(&irq);
    dq_guest_timer_set_reload(&irq, 0, 0xFFFEu);
    dq_guest_timer_set_control(&irq, 0, DQ_TIMER_START);
    irq.timers[0].counter = 0xFFFEu;
    dq_guest_irq_advance(&irq, 4u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 0xFFFEu);
    CHECK_EQ_INT(irq.overflows, 2u);
}

TEST_CASE(test_guest_timer_cascade_is_deferred) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_timer_set_reload(&irq, 1, 0u);
    dq_guest_timer_set_control(&irq, 1,
                               (uint16_t)(DQ_TIMER_START | DQ_TIMER_CASCADE));
    dq_guest_irq_advance(&irq, 1000u);
    /* Named deferral: a cascaded timer does not advance from elapsed cycles,
     * so a chained-timer game is not silently mis-timed. */
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 1), 0u);
    CHECK_EQ_INT(irq.overflows, 0u);
}

TEST_CASE(test_guest_timer_counter_write_sets_reload_and_counter) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    /* Initialize64BitTimer writes the counter and then starts the timer. */
    dq_guest_timer_write_counter(&irq, 0, 0x8000u);
    CHECK_EQ_INT(irq.timers[0].reload, 0x8000u);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 0x8000u);

    /* A start edge is a no-op for the value: the reload already equals it. */
    dq_guest_timer_set_control(&irq, 0, DQ_TIMER_START);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, 0), 0x8000u);

    /* Out-of-range writes are ignored, like the other register writes. */
    dq_guest_timer_write_counter(&irq, 4u, 0x1234u);
    CHECK_EQ_INT(irq.timers[0].reload, 0x8000u);
}

TEST_CASE(test_guest_timer_out_of_range_index_is_ignored) {
    dq_guest_irq irq;
    dq_guest_irq_init(&irq);
    dq_guest_timer_set_reload(&irq, DQ_GUEST_TIMER_COUNT, 0x1234u);
    dq_guest_timer_set_control(&irq, 99u, DQ_TIMER_START);
    CHECK_EQ_INT(dq_guest_timer_counter(&irq, DQ_GUEST_TIMER_COUNT), 0u);
    CHECK_EQ_INT(irq.timers[0].control, 0u);
}

void test_guest_irq_all(void) {
    test_guest_irq_entry_builds_the_exception_state();
    test_guest_irq_leave_restores_the_interrupted_state();
    test_guest_irq_entry_is_masked();
    test_guest_irq_deliverable_rule();
    test_guest_irq_stack_from_constants();
    test_guest_irq_reset_values();
    test_guest_timer_start_edge_loads_reload();
    test_guest_timer_prescaler();
    test_guest_timer_overflow_raises_one_request();
    test_guest_timer_ie_gates_the_request();
    test_guest_irq_ime_gates_and_cpsr_i_blocks_delivery();
    test_guest_irq_acknowledge_is_write_one_to_clear();
    test_guest_irq_two_timers_are_deterministic();
    test_guest_timer_reload_wraps_arithmetic();
    test_guest_timer_counter_write_sets_reload_and_counter();
    test_guest_timer_cascade_is_deferred();
    test_guest_timer_out_of_range_index_is_ignored();
}
