#include "dqix3ds/guest_cpu.h"

#include <string.h>

static bool mode_has_spsr(dq_cpu_mode mode) {
    return mode == DQ_CPU_MODE_FIQ || mode == DQ_CPU_MODE_IRQ ||
           mode == DQ_CPU_MODE_SUPERVISOR || mode == DQ_CPU_MODE_ABORT ||
           mode == DQ_CPU_MODE_UNDEFINED;
}

static bool mode_is_valid(dq_cpu_mode mode) {
    return dq_cpu_bank_for_mode(mode) != DQ_CPU_BANK_COUNT;
}

/* There is no separate initialization flag: the struct is the generated-code
 * ABI and cannot carry an extra word. A zeroed object (mode 0) and any illegal
 * mode are rejected, which is the same guarantee the old flag provided while
 * remaining compatible with generated code that writes CPSR directly. */
static bool cpu_is_valid(const dq_guest_cpu *cpu) {
    if (!cpu) {
        return false;
    }
    return mode_is_valid((dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK));
}

static bool switch_active_bank(dq_guest_cpu *cpu, dq_cpu_mode new_mode) {
    const dq_cpu_mode old_mode =
        (dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK);
    const dq_cpu_bank old_bank = dq_cpu_bank_for_mode(old_mode);
    const dq_cpu_bank new_bank = dq_cpu_bank_for_mode(new_mode);

    if (old_bank == new_bank) {
        cpu->cpsr = (cpu->cpsr & ~DQ_CPSR_MODE_MASK) | (uint32_t)new_mode;
        return true;
    }

    cpu->banked_sp[old_bank] = cpu->r[13];
    cpu->banked_lr[old_bank] = cpu->r[14];

    if (old_mode == DQ_CPU_MODE_FIQ || new_mode == DQ_CPU_MODE_FIQ) {
        uint32_t *old_r8_12 = old_mode == DQ_CPU_MODE_FIQ
                                  ? cpu->r8_12_fiq
                                  : cpu->r8_12_user;
        const uint32_t *new_r8_12 = new_mode == DQ_CPU_MODE_FIQ
                                        ? cpu->r8_12_fiq
                                        : cpu->r8_12_user;
        for (unsigned i = 0; i < 5; i++) {
            old_r8_12[i] = cpu->r[8 + i];
        }
        for (unsigned i = 0; i < 5; i++) {
            cpu->r[8 + i] = new_r8_12[i];
        }
    }

    cpu->r[13] = cpu->banked_sp[new_bank];
    cpu->r[14] = cpu->banked_lr[new_bank];
    cpu->cpsr = (cpu->cpsr & ~DQ_CPSR_MODE_MASK) | (uint32_t)new_mode;
    return true;
}

bool dq_cpu_init(dq_guest_cpu *cpu) {
    if (!cpu) {
        return false;
    }
    memset(cpu, 0, sizeof *cpu);
    cpu->cpsr = DQ_CPU_CPSR_RESET;
    return true;
}

bool dq_cpu_reset(dq_guest_cpu *cpu) {
    return dq_cpu_init(cpu);
}

bool dq_cpu_is_initialized(const dq_guest_cpu *cpu) {
    return cpu_is_valid(cpu);
}

dq_guest_cpu *dq_cpu_bind(void *arm_cpu_state) {
    dq_guest_cpu *cpu = (dq_guest_cpu *)arm_cpu_state;
    return cpu_is_valid(cpu) ? cpu : NULL;
}

dq_cpu_bank dq_cpu_bank_for_mode(dq_cpu_mode mode) {
    switch (mode) {
    case DQ_CPU_MODE_USER:
    case DQ_CPU_MODE_SYSTEM:
        return DQ_CPU_BANK_USER;
    case DQ_CPU_MODE_FIQ:
        return DQ_CPU_BANK_FIQ;
    case DQ_CPU_MODE_IRQ:
        return DQ_CPU_BANK_IRQ;
    case DQ_CPU_MODE_SUPERVISOR:
        return DQ_CPU_BANK_SUPERVISOR;
    case DQ_CPU_MODE_ABORT:
        return DQ_CPU_BANK_ABORT;
    case DQ_CPU_MODE_UNDEFINED:
        return DQ_CPU_BANK_UNDEFINED;
    default:
        return DQ_CPU_BANK_COUNT;
    }
}

dq_cpu_mode dq_cpu_get_mode(const dq_guest_cpu *cpu) {
    if (!cpu_is_valid(cpu)) {
        return (dq_cpu_mode)0;
    }
    return (dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK);
}

bool dq_cpu_set_mode(dq_guest_cpu *cpu, dq_cpu_mode mode) {
    if (!cpu_is_valid(cpu) || !mode_is_valid(mode)) {
        return false;
    }
    return switch_active_bank(cpu, mode);
}

bool dq_cpu_get_reg(const dq_guest_cpu *cpu, unsigned index, uint32_t *out) {
    if (!cpu_is_valid(cpu) || !out || index >= DQ_CPU_REGISTER_COUNT) {
        return false;
    }
    *out = cpu->r[index];
    return true;
}

bool dq_cpu_set_reg(dq_guest_cpu *cpu, unsigned index, uint32_t value) {
    if (!cpu_is_valid(cpu) || index >= DQ_CPU_REGISTER_COUNT) {
        return false;
    }
    cpu->r[index] = value;
    return true;
}

bool dq_cpu_get_cpsr(const dq_guest_cpu *cpu, uint32_t *out) {
    if (!cpu_is_valid(cpu) || !out) {
        return false;
    }
    *out = cpu->cpsr;
    return true;
}

bool dq_cpu_set_cpsr(dq_guest_cpu *cpu, uint32_t value) {
    if (!cpu_is_valid(cpu)) {
        return false;
    }
    const dq_cpu_mode new_mode =
        (dq_cpu_mode)(value & DQ_CPSR_MODE_MASK);
    if (!mode_is_valid(new_mode)) {
        return false;
    }

    const dq_cpu_mode old_mode =
        (dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK);
    if (new_mode != old_mode && !switch_active_bank(cpu, new_mode)) {
        return false;
    }
    cpu->cpsr = value;
    return true;
}

bool dq_cpu_get_spsr(const dq_guest_cpu *cpu, dq_cpu_mode mode,
                     uint32_t *out) {
    if (!cpu_is_valid(cpu) || !out || !mode_has_spsr(mode)) {
        return false;
    }
    *out = cpu->banked_spsr[dq_cpu_bank_for_mode(mode)];
    return true;
}

bool dq_cpu_set_spsr(dq_guest_cpu *cpu, dq_cpu_mode mode, uint32_t value) {
    if (!cpu_is_valid(cpu) || !mode_has_spsr(mode)) {
        return false;
    }
    cpu->banked_spsr[dq_cpu_bank_for_mode(mode)] = value;
    return true;
}

bool dq_cpu_condition_passed(const dq_guest_cpu *cpu, unsigned condition) {
    if (!cpu_is_valid(cpu) || condition > 15u) {
        return false;
    }

    const bool n = (cpu->cpsr & DQ_CPSR_N_BIT) != 0;
    const bool z = (cpu->cpsr & DQ_CPSR_Z_BIT) != 0;
    const bool c = (cpu->cpsr & DQ_CPSR_C_BIT) != 0;
    const bool v = (cpu->cpsr & DQ_CPSR_V_BIT) != 0;

    switch (condition) {
    case 0x0: /* EQ */
        return z;
    case 0x1: /* NE */
        return !z;
    case 0x2: /* CS/HS */
        return c;
    case 0x3: /* CC/LO */
        return !c;
    case 0x4: /* MI */
        return n;
    case 0x5: /* PL */
        return !n;
    case 0x6: /* VS */
        return v;
    case 0x7: /* VC */
        return !v;
    case 0x8: /* HI */
        return c && !z;
    case 0x9: /* LS */
        return !c || z;
    case 0xA: /* GE */
        return n == v;
    case 0xB: /* LT */
        return n != v;
    case 0xC: /* GT */
        return !z && n == v;
    case 0xD: /* LE */
        return z || n != v;
    case 0xE: /* AL */
        return true;
    case 0xF: /* NV/reserved */
        return false;
    default:
        return false;
    }
}
