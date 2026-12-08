#include "dqix3ds/guest_irq.h"

#include <string.h>

static bool timer_index_valid(unsigned index) {
    return index < DQ_GUEST_TIMER_COUNT;
}

void dq_guest_irq_init(dq_guest_irq *irq) {
    memset(irq, 0, sizeof *irq);
}

void dq_guest_timer_set_reload(dq_guest_irq *irq, unsigned index,
                               uint16_t reload) {
    if (!timer_index_valid(index)) {
        return;
    }
    /* GBATEK: writing the reload initialises the reload value; the current
     * counter only takes it on an overflow or a 0->1 start edge. */
    irq->timers[index].reload = reload;
}

void dq_guest_timer_write_counter(dq_guest_irq *irq, unsigned index,
                                  uint16_t value) {
    if (!timer_index_valid(index)) {
        return;
    }
    /* GBATEK: a write to the counter sets the reload and the counter to the
     * written value. The prescaler phase is left alone; only a start edge
     * resets it. */
    irq->timers[index].reload = value;
    irq->timers[index].counter = value;
}

void dq_guest_timer_set_control(dq_guest_irq *irq, unsigned index,
                                uint16_t control) {
    if (!timer_index_valid(index)) {
        return;
    }
    dq_guest_timer *t = &irq->timers[index];
    const bool was_started = (t->control & DQ_TIMER_START) != 0u;
    const bool now_started = (control & DQ_TIMER_START) != 0u;
    t->control = control;
    if (!was_started && now_started) {
        /* GBATEK: the reload is copied into the counter when the start bit
         * changes 0->1, and the divider restarts with it. */
        t->counter = t->reload;
        t->phase = 0;
    }
}

uint16_t dq_guest_timer_counter(const dq_guest_irq *irq, unsigned index) {
    if (!timer_index_valid(index)) {
        return 0;
    }
    return irq->timers[index].counter;
}

void dq_guest_irq_write_ie(dq_guest_irq *irq, uint32_t mask) {
    irq->ie = mask;
}

void dq_guest_irq_write_ime(dq_guest_irq *irq, uint32_t value) {
    /* Only bit 0 exists; hardware drops the rest, and the crt0 does write a
     * full word here. */
    irq->ime = value & 1u;
}

uint32_t dq_guest_irq_read_if(const dq_guest_irq *irq) {
    return irq->iflags;
}

void dq_guest_irq_acknowledge(dq_guest_irq *irq, uint32_t mask) {
    /* Write 1 to clear; a 0 bit is no change (GBATEK, "DS Interrupts"). */
    irq->iflags &= ~mask;
}

void dq_guest_irq_raise(dq_guest_irq *irq, uint32_t bits) {
    if (irq == NULL) {
        return;
    }
    irq->iflags |= bits;
}

/* Advances one started timer by `ticks` counted increments, applying reload on
 * each wrap. Returns the number of wraps. Split out so the multi-wrap case is
 * arithmetic rather than a loop over guest cycles. */
static uint32_t timer_advance_ticks(dq_guest_timer *t, uint64_t ticks) {
    if (ticks == 0u) {
        return 0;
    }
    const uint64_t value = (uint64_t)t->counter + ticks;
    if (value < 0x10000u) {
        t->counter = (uint16_t)value;
        return 0;
    }
    if (t->reload == 0u) {
        t->counter = (uint16_t)(value & 0xFFFFu);
        return (uint32_t)(value >> 16);
    }
    /* After the first wrap the counter restarts at `reload`, so the period is
     * 0x10000 - reload. */
    const uint32_t period = 0x10000u - (uint32_t)t->reload;
    const uint64_t rem = value - 0x10000u;
    t->counter = (uint16_t)((uint32_t)t->reload + (uint32_t)(rem % period));
    return (uint32_t)(1u + rem / period);
}

void dq_guest_irq_advance(dq_guest_irq *irq, uint32_t guest_cycles) {
    for (unsigned i = 0; i < DQ_GUEST_TIMER_COUNT; i++) {
        dq_guest_timer *t = &irq->timers[i];
        if ((t->control & DQ_TIMER_START) == 0u) {
            continue;
        }
        /* Cascade is deferred (header): timer N+1 in cascade mode counts on
         * timer N's overflow, not on elapsed cycles. Skipping it is visible
         * and reproducible, unlike approximating it as a normal timer. */
        if (i != 0u && (t->control & DQ_TIMER_CASCADE) != 0u) {
            continue;
        }
        /* Bits 0-1 select F/1, F/64, F/256, F/1024 (GBATEK, "GBA Timers"). */
        static const uint32_t prescale_table[4] = {1u, 64u, 256u, 1024u};
        const uint32_t prescale =
            prescale_table[t->control & DQ_TIMER_PRESCALE_MASK];
        t->phase += guest_cycles;
        const uint64_t ticks = t->phase / prescale;
        t->phase %= prescale;
        const uint32_t wraps = timer_advance_ticks(t, ticks);
        if (wraps == 0u) {
            continue;
        }
        irq->overflows += wraps;
        if ((t->control & DQ_TIMER_IRQ) != 0u) {
            irq->iflags |= 1u << (3u + i);
        }
    }
}

uint32_t dq_guest_irq_pending(const dq_guest_irq *irq) {
    if ((irq->ime & 1u) == 0u) {
        return 0;
    }
    return irq->iflags & irq->ie;
}

uint32_t dq_guest_irq_next(const dq_guest_irq *irq) {
    const uint32_t pending = dq_guest_irq_pending(irq);
    if (pending == 0u) {
        return 0;
    }
    /* Lowest set bit; the runtime's deterministic order, not a hardware
     * priority claim (header). */
    return pending & (0u - pending);
}

bool dq_guest_irq_deliverable(const dq_guest_irq *irq, uint32_t cpsr) {
    if (irq == NULL) {
        return false;
    }
    if ((cpsr & DQ_CPSR_I_BIT) != 0u) {
        return false;
    }
    if ((cpsr & DQ_CPSR_MODE_MASK) == (uint32_t)DQ_CPU_MODE_IRQ) {
        return false;
    }
    return dq_guest_irq_pending(irq) != 0u;
}

dq_guest_irq_step_info dq_guest_irq_step(dq_guest_irq *irq,
                                        uint32_t guest_cycles, bool cpsr_i) {
    dq_guest_irq_step_info info;
    dq_guest_irq_advance(irq, guest_cycles);
    info.pending = dq_guest_irq_pending(irq);
    info.source = dq_guest_irq_next(irq);
    /* Same rule as the host comparison (dq_guest_irq_deliverable): the mode test
     * needs the caller's live CPSR, which this signature does not carry, so only
     * the CPSR.I half is applied here and the entry itself re-checks the rest. */
    info.deliverable =
        dq_guest_irq_deliverable(irq, cpsr_i ? DQ_CPSR_I_BIT : 0u);
    return info;
}

const char *dq_guest_irq_entry_name(dq_guest_irq_entry_result result) {
    switch (result) {
    case DQ_GUEST_IRQ_ENTERED:
        return "entered";
    case DQ_GUEST_IRQ_MASKED_CPSR_I:
        return "masked-cpsr-i";
    case DQ_GUEST_IRQ_MASKED_IME:
        return "masked-ime";
    case DQ_GUEST_IRQ_MASKED_IE:
        return "masked-ie";
    case DQ_GUEST_IRQ_REFUSED_NO_HANDLER:
        return "no-handler";
    case DQ_GUEST_IRQ_REFUSED_NO_STACK:
        return "no-irq-stack";
    case DQ_GUEST_IRQ_REFUSED_STATE:
        return "invalid-state";
    }
    return "unknown";
}

const char *dq_guest_irq_leave_name(dq_guest_irq_leave_result result) {
    switch (result) {
    case DQ_GUEST_IRQ_LEFT:
        return "left";
    case DQ_GUEST_IRQ_LEAVE_NOT_DUE:
        return "not-due";
    case DQ_GUEST_IRQ_LEAVE_REFUSED_STATE:
        return "invalid-state";
    }
    return "unknown";
}

dq_guest_irq_leave_result dq_guest_irq_leave(dq_guest_cpu *cpu) {
    if (!dq_cpu_is_initialized(cpu)) {
        return DQ_GUEST_IRQ_LEAVE_REFUSED_STATE;
    }
    if ((cpu->cpsr & DQ_CPSR_MODE_MASK) != (uint32_t)DQ_CPU_MODE_IRQ) {
        return DQ_GUEST_IRQ_LEAVE_NOT_DUE;
    }
    const dq_cpu_bank bank = dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ);
    const uint32_t lr = cpu->banked_lr[bank];
    /* LR_irq is what entry wrote (interrupted + 4). The guest's trampoline
     * returns to it, so reaching it is the return stub's cue. */
    if (lr == 0u || (cpu->r[15] & ~1u) != (lr & ~1u)) {
        return DQ_GUEST_IRQ_LEAVE_NOT_DUE;
    }
    const uint32_t spsr = cpu->banked_spsr[bank];
    const uint32_t mode = spsr & DQ_CPSR_MODE_MASK;
    /* An interrupted CPSR never had IRQ mode: refuse rather than "restore" a
     * frame that entry could not have built. */
    if (mode == (uint32_t)DQ_CPU_MODE_IRQ) {
        return DQ_GUEST_IRQ_LEAVE_REFUSED_STATE;
    }
    /* The mode switch banks the live R13/R14 back into the IRQ bank and loads
     * the interrupted bank's, which is the SP the interrupted code must see. */
    if (!dq_cpu_set_mode(cpu, (dq_cpu_mode)mode)) {
        return DQ_GUEST_IRQ_LEAVE_REFUSED_STATE;
    }
    cpu->cpsr = spsr;
    cpu->r[15] = lr;
    return DQ_GUEST_IRQ_LEFT;
}

uint32_t dq_guest_irq_stack_from_constants(uint32_t dtcm_base) {
    if (dtcm_base == 0u) {
        return 0u;
    }
    /* The crt0's own operands: +0x3FC0, -0x40, -4 (0x02000838-0x02000840). */
    uint32_t sp = dtcm_base + 0x3FC0u - 0x40u - 4u;
    /* `tst sp,#4; beq ...; sub sp,sp,#4` (0x02000844-0x02000850). */
    if ((sp & 4u) == 0u) {
        sp -= 4u;
    }
    return sp;
}

dq_guest_irq_entry_result dq_guest_irq_enter(dq_guest_irq *irq,
                                             dq_guest_cpu *cpu,
                                             uint32_t interrupted_pc,
                                             uint32_t handler) {
    if (irq == NULL || !dq_cpu_is_initialized(cpu)) {
        return DQ_GUEST_IRQ_REFUSED_STATE;
    }
    if ((cpu->cpsr & DQ_CPSR_I_BIT) != 0u) {
        return DQ_GUEST_IRQ_MASKED_CPSR_I;
    }
    if ((irq->ime & 1u) == 0u) {
        return DQ_GUEST_IRQ_MASKED_IME;
    }
    if ((irq->ie & irq->iflags) == 0u) {
        return DQ_GUEST_IRQ_MASKED_IE;
    }
    if (handler == 0u) {
        return DQ_GUEST_IRQ_REFUSED_NO_HANDLER;
    }
    /* Both the BIOS IRQ entry (0xFFFF0274 `push {r0,r1,r2,r3,ip,lr}`) and the
     * guest's own trampoline (0x01FF8000 `push {lr}`) push before doing anything
     * else, so entering with an unset IRQ bank SP sends the first store to
     * 0xFFFFFFFC. The stack is the firmware's to supply and no file this project
     * holds defines it (CTR-210), so refuse with a name instead of guessing. */
    if (cpu->banked_sp[dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ)] == 0u) {
        return DQ_GUEST_IRQ_REFUSED_NO_STACK;
    }

    const uint32_t saved_cpsr = cpu->cpsr;
    /* LR_irq points at the instruction *after* the interrupted one: +4 in ARM
     * state, +2 in Thumb (GBATEK, "ARM Exception Handling"). The old runtime
     * entry hard-coded +4, so a Thumb interruption returned four bytes past
     * the resume point (CTR-254). */
    const uint32_t return_step =
        (saved_cpsr & DQ_CPSR_T_BIT) != 0u ? 2u : 4u;
    const dq_cpu_bank bank = dq_cpu_bank_for_mode(DQ_CPU_MODE_IRQ);
    /* The mode switch moves R13/R14 into their banks, so LR_irq and SPSR_irq
     * are written first: after it they are the live registers. */
    cpu->banked_lr[bank] = interrupted_pc + return_step;
    cpu->banked_spsr[bank] = saved_cpsr;
    if (!dq_cpu_set_mode(cpu, DQ_CPU_MODE_IRQ)) {
        return DQ_GUEST_IRQ_REFUSED_STATE;
    }
    cpu->cpsr |= DQ_CPSR_I_BIT;
    cpu->cpsr &= ~DQ_CPSR_T_BIT;
    cpu->r[15] = handler;
    return DQ_GUEST_IRQ_ENTERED;
}
