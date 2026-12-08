/* Host-side runtime shim for the CTR-016 comparison harness.
 *
 * The emitted bank calls the ndsrecomp runtime ABI. The harness supplies the
 * dispatch, CPU state, condition and NR helpers itself, but none of the PSR or
 * coprocessor ones, so a bank that uses them cannot link without these
 * definitions.
 *
 * This file is the *comparison* adapter only: the reference interpreter routes
 * MCR/MRC to the harness bus (which has no CP15 model, so the calls do
 * nothing), and its MSR/exception-return semantics are mirrored here so the
 * generated bank and the interpreter see the same state. It is not the CTR
 * bridge runtime; src/core/generated_runtime.c owns that policy.
 */
#include "runtime_arm.h"

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/memory.h"

/* Counts mode switches into IRQ mode, so a banked stack the guest wrote can be
 * told apart from one it never wrote (CTR-210). Defined by the harness. */
extern unsigned g_dbg_sw_to_irq;

/* Mode -> bank. User (0x10) and System (0x1F) share the user bank. */
static unsigned mode_to_bank(uint32_t cpsr) {
    switch (cpsr & 0x1Fu) {
    case 0x11u: /* FIQ */
        return 1u;
    case 0x12u: /* IRQ */
        return 2u;
    case 0x13u: /* Supervisor */
        return 3u;
    case 0x17u: /* Abort */
        return 4u;
    case 0x1Bu: /* Undefined */
        return 5u;
    default: /* User and System */
        return 0u;
    }
}

static void bank_out(unsigned bank) {
    g_cpu.banked_sp[bank] = g_cpu.R[13];
    g_cpu.banked_lr[bank] = g_cpu.R[14];
    if (bank == 1u) {
        for (unsigned i = 0; i < 5u; ++i) {
            g_cpu.r8_12_fiq[i] = g_cpu.R[8u + i];
        }
    } else {
        for (unsigned i = 0; i < 5u; ++i) {
            g_cpu.r8_12_user[i] = g_cpu.R[8u + i];
        }
    }
}

static void bank_in(unsigned bank) {
    g_cpu.R[13] = g_cpu.banked_sp[bank];
    g_cpu.R[14] = g_cpu.banked_lr[bank];
    const uint32_t *source =
        (bank == 1u) ? g_cpu.r8_12_fiq : g_cpu.r8_12_user;
    for (unsigned i = 0; i < 5u; ++i) {
        g_cpu.R[8u + i] = source[i];
    }
}

uint32_t runtime_read_user_reg(uint32_t reg) {
    reg &= 15u;
    const uint32_t mode = g_cpu.cpsr & 0x1Fu;
    if (reg < 8u || reg == 15u) return g_cpu.R[reg];
    if (reg < 13u) {
        return (mode == 0x11u) ? g_cpu.r8_12_user[reg - 8u] : g_cpu.R[reg];
    }
    if (mode == 0x10u || mode == 0x1Fu) return g_cpu.R[reg];
    return (reg == 13u) ? g_cpu.banked_sp[0] : g_cpu.banked_lr[0];
}

void runtime_write_user_reg(uint32_t reg, uint32_t value) {
    reg &= 15u;
    const uint32_t mode = g_cpu.cpsr & 0x1Fu;
    if (reg < 8u || reg == 15u) {
        g_cpu.R[reg] = value;
        return;
    }
    if (reg < 13u) {
        if (mode == 0x11u) g_cpu.r8_12_user[reg - 8u] = value;
        else g_cpu.R[reg] = value;
        return;
    }
    if (mode == 0x10u || mode == 0x1Fu) {
        g_cpu.R[reg] = value;
    } else if (reg == 13u) {
        g_cpu.banked_sp[0] = value;
    } else {
        g_cpu.banked_lr[0] = value;
    }
}

uint32_t runtime_mrs_spsr(void) {
    return g_cpu.banked_spsr[mode_to_bank(g_cpu.cpsr)];
}

void runtime_msr_spsr(uint32_t value, uint32_t mask) {
    const unsigned bank = mode_to_bank(g_cpu.cpsr);
    if (bank == 0u) return; /* User/System have no SPSR. */
    uint32_t bytes = 0u;
    if (mask & 1u) bytes |= 0x000000FFu;
    if (mask & 2u) bytes |= 0x0000FF00u;
    if (mask & 4u) bytes |= 0x00FF0000u;
    if (mask & 8u) bytes |= 0xFF000000u;
    g_cpu.banked_spsr[bank] =
        (g_cpu.banked_spsr[bank] & ~bytes) | (value & bytes);
}

void runtime_msr_cpsr(uint32_t value, uint32_t mask) {
    uint32_t bytes = 0u;
    if (mask & 1u) bytes |= 0x000000FFu;
    if (mask & 2u) bytes |= 0x0000FF00u;
    if (mask & 4u) bytes |= 0x00FF0000u;
    if (mask & 8u) bytes |= 0xFF000000u;
    if ((g_cpu.cpsr & 0x1Fu) == 0x10u) bytes &= 0xFF000000u;
    if (bytes == 0u) return;

    const uint32_t old = g_cpu.cpsr;
    const uint32_t next = (old & ~bytes) | (value & bytes);
    const unsigned old_bank = mode_to_bank(old);
    const unsigned new_bank = mode_to_bank(next);
    g_cpu.cpsr = next;
    if (old_bank != new_bank) {
        bank_out(old_bank);
        bank_in(new_bank);
        if (new_bank == 2u) ++g_dbg_sw_to_irq;
    }
}

void runtime_coproc_write(uint32_t cp_num, uint32_t op1, uint32_t crn,
                          uint32_t crm, uint32_t op2, uint32_t value) {
    (void)cp_num;
    (void)op1;
    (void)crn;
    (void)crm;
    (void)op2;
    (void)value;
    /* The harness bus has no CP15 model, so the interpreter's MCR does
     * nothing; mirror that for the comparison. */
}

uint32_t runtime_coproc_read(uint32_t cp_num, uint32_t op1, uint32_t crn,
                             uint32_t crm, uint32_t op2) {
    (void)cp_num;
    (void)op1;
    (void)crn;
    (void)crm;
    (void)op2;
    return 0u;
}

void runtime_exception_return(uint32_t new_pc) {
    uint32_t old = g_cpu.cpsr;
    uint32_t old_mode = old & 0x1Fu;
    if (old_mode == 0x10u || old_mode == 0x1Fu) {
        /* User/System have no SPSR; set PC only. */
        g_cpu.R[15] = new_pc;
        return;
    }
    const unsigned old_bank = mode_to_bank(old);
    const uint32_t spsr = g_cpu.banked_spsr[old_bank];
    bank_out(old_bank);
    g_cpu.cpsr = spsr;
    bank_in(mode_to_bank(spsr));
    g_cpu.R[15] = new_pc;
}

/* The comparison harness maps palette RAM and OAM straight into the port's
 * dq_ds_vram stores (harness.cpp mem_at), so it never builds the port's region
 * bus and there is nothing for src/core/ds_vram.c's attach call to attach to. */
bool dq_bus_attach_io(dq_bus *bus, const dq_bus_io_region *region) {
    (void)bus;
    (void)region;
    return false;
}
