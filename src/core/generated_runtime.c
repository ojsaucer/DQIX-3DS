#include "dqix3ds/generated_runtime.h"

#include <string.h>

static dq_runtime *g_active_runtime;

static dq_guest_cpu *active_cpu(void) {
    return g_active_runtime ? g_active_runtime->cpu : NULL;
}

static void record_fault(dq_runtime *rt, dq_runtime_fault fault, uint32_t pc) {
    if (rt->fault == DQ_RUNTIME_FAULT_NONE) {
        rt->fault = fault;
        rt->fault_pc = pc;
    }
    rt->stop_requested = true;
}

bool dq_runtime_init(dq_runtime *rt, dq_guest_cpu *cpu, dq_bus *bus) {
    if (!rt || !cpu || !bus) {
        return false;
    }
    if (g_active_runtime == rt) {
        g_active_runtime = NULL;
    }
    memset(rt, 0, sizeof *rt);
    rt->cpu = cpu;
    rt->bus = bus;
    return true;
}

bool dq_runtime_register_bank(dq_runtime *rt, const dq_generated_bank *bank) {
    if (!rt || !bank || !bank->lookup || bank->count == 0 || rt->bank) {
        return false;
    }
    rt->bank = bank;
    return true;
}

void dq_runtime_unregister_bank(dq_runtime *rt) {
    if (rt) {
        rt->bank = NULL;
    }
}

void dq_runtime_reset(dq_runtime *rt) {
    if (!rt || !rt->cpu) {
        return;
    }
    if (g_active_runtime == rt) {
        g_active_runtime = NULL; /* reset hands control back to the host */
    }
    if (!dq_cpu_init(rt->cpu)) {
        return;
    }
    rt->return_depth = 0;
    rt->insns = 0;
    rt->stop_requested = false;
    rt->fault = DQ_RUNTIME_FAULT_NONE;
    rt->fault_pc = 0;
    rt->fault_addr = 0;
    rt->fault_width = 0;
    rt->fault_write = false;
    rt->depth = 0;
    rt->dispatches = 0;
    rt->misses = 0;
    rt->pushes = 0;
    rt->returns = 0;
    rt->cancelled = 0;
    rt->overflows = 0;
    rt->exchanges = 0;
}

void dq_runtime_set_instruction_budget(dq_runtime *rt, uint32_t insns) {
    if (rt) {
        rt->insn_budget = insns;
    }
}

bool dq_runtime_enter(dq_runtime *rt, uint32_t pc) {
    if (!rt || !rt->cpu || !rt->bank) {
        return false;
    }
    g_active_runtime = rt;
    rt->stop_requested = false;
    rt->fault = DQ_RUNTIME_FAULT_NONE;
    rt->depth = 0;
    dq_runtime_dispatch(rt, pc, true);
    return rt->fault == DQ_RUNTIME_FAULT_NONE && !rt->stop_requested;
}

void dq_runtime_dispatch(dq_runtime *rt, uint32_t pc, bool exchange) {
    if (!rt || !rt->cpu || !rt->bank) {
        return;
    }
    if (rt->stop_requested) {
        return;
    }
    if (rt->depth >= DQ_RUNTIME_MAX_DISPATCH_DEPTH) {
        rt->overflows++;
        record_fault(rt, DQ_RUNTIME_FAULT_RETURN_STACK, pc);
        return;
    }

    const uint32_t addr = pc & ~1u;
    unsigned thumb;
    if (exchange) {
        thumb = pc & 1u;
        rt->exchanges++;
        if (thumb) {
            rt->cpu->cpsr |= DQ_CPSR_T_BIT;
        } else {
            rt->cpu->cpsr &= ~DQ_CPSR_T_BIT;
        }
    } else {
        thumb = (rt->cpu->cpsr & DQ_CPSR_T_BIT) ? 1u : 0u;
    }

    void (*fn)(void) = NULL;
    if (!rt->bank->lookup(rt->bank->context, addr, thumb, &fn) || !fn) {
        rt->misses++;
        record_fault(rt, DQ_RUNTIME_FAULT_DISPATCH, pc);
        return;
    }

    rt->cpu->r[15] = addr;
    rt->dispatches++;
    rt->depth++;
    fn();
    rt->depth--;
}

void dq_runtime_call_push(dq_runtime *rt, uint32_t return_pc) {
    if (!rt) {
        return;
    }
    if (rt->return_depth >= DQ_RUNTIME_RETURN_STACK_DEPTH) {
        rt->overflows++;
        record_fault(rt, DQ_RUNTIME_FAULT_RETURN_STACK, return_pc);
        return;
    }
    rt->return_stack[rt->return_depth++] = return_pc;
    rt->pushes++;
}

bool dq_runtime_call_should_return(dq_runtime *rt, uint32_t target_pc) {
    if (!rt || rt->return_depth == 0) {
        return false;
    }
    if (rt->return_stack[rt->return_depth - 1] != target_pc) {
        return false;
    }
    rt->return_depth--;
    rt->returns++;
    return true;
}

void dq_runtime_call_cancel(dq_runtime *rt, uint32_t return_pc) {
    if (!rt || rt->return_depth == 0) {
        return;
    }
    if (rt->return_stack[rt->return_depth - 1] != return_pc) {
        return;
    }
    rt->return_depth--;
    rt->cancelled++;
}

void dq_runtime_bus_fault(dq_runtime *rt, uint32_t address, unsigned width,
                          bool write) {
    if (!rt) {
        return;
    }
    rt->fault_addr = address;
    rt->fault_width = width;
    rt->fault_write = write;
    record_fault(rt, DQ_RUNTIME_FAULT_BUS, rt->cpu ? rt->cpu->r[15] : 0u);
}

void dq_runtime_dispatch_fault(dq_runtime *rt, uint32_t pc) {
    if (!rt) {
        return;
    }
    rt->misses++;
    record_fault(rt, DQ_RUNTIME_FAULT_DISPATCH, pc);
}

void dq_runtime_request_stop(dq_runtime *rt) {
    if (!rt) {
        return;
    }
    if (!rt->stop_requested) {
        rt->stop_requested = true;
        if (rt->fault == DQ_RUNTIME_FAULT_NONE) {
            rt->fault = DQ_RUNTIME_FAULT_STOP;
            rt->fault_pc = rt->cpu ? rt->cpu->r[15] : 0u;
        }
    }
}

bool dq_runtime_stopped(const dq_runtime *rt) {
    return rt && rt->stop_requested;
}

bool dq_runtime_should_yield(const dq_runtime *rt) {
    if (!rt) {
        return true;
    }
    if (rt->stop_requested) {
        return true;
    }
    return rt->insn_budget != 0u && rt->insns >= rt->insn_budget;
}

dq_runtime *dq_runtime_active(void) {
    return g_active_runtime;
}

dq_guest_cpu *dq_runtime_active_cpu(void) {
    return active_cpu();
}

int arm_cond_passes(unsigned condition) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu || !dq_cpu_is_initialized(cpu)) {
        return 0;
    }
    return dq_cpu_condition_passed(cpu, condition) ? 1 : 0;
}

void arm_set_nz(uint32_t result) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu) {
        return;
    }
    cpu->cpsr &= ~(DQ_CPSR_N_BIT | DQ_CPSR_Z_BIT);
    if (result & 0x80000000u) {
        cpu->cpsr |= DQ_CPSR_N_BIT;
    }
    if (result == 0u) {
        cpu->cpsr |= DQ_CPSR_Z_BIT;
    }
}

void arm_set_nzc_logic(uint32_t result, uint32_t shifter_carry) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu) {
        return;
    }
    arm_set_nz(result);
    cpu->cpsr = (cpu->cpsr & ~DQ_CPSR_C_BIT) |
                (shifter_carry ? DQ_CPSR_C_BIT : 0u);
}

void arm_set_nzcv_add(uint32_t a, uint32_t b, uint32_t result) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu) {
        return;
    }
    const uint64_t wide = (uint64_t)a + (uint64_t)b;
    const uint32_t carry = wide > 0xFFFFFFFFu;
    const uint32_t overflow = ((a ^ result) & (b ^ result)) >> 31;
    arm_set_nz(result);
    cpu->cpsr = (cpu->cpsr & ~(DQ_CPSR_C_BIT | DQ_CPSR_V_BIT)) |
                (carry ? DQ_CPSR_C_BIT : 0u) |
                (overflow ? DQ_CPSR_V_BIT : 0u);
}

void arm_set_nzcv_adc(uint32_t a, uint32_t b, uint32_t c_in, uint32_t result) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu) {
        return;
    }
    const uint64_t wide = (uint64_t)a + (uint64_t)b + (uint64_t)c_in;
    const uint32_t carry = wide > 0xFFFFFFFFu;
    const uint32_t overflow = ((a ^ result) & (b ^ result)) >> 31;
    arm_set_nz(result);
    cpu->cpsr = (cpu->cpsr & ~(DQ_CPSR_C_BIT | DQ_CPSR_V_BIT)) |
                (carry ? DQ_CPSR_C_BIT : 0u) |
                (overflow ? DQ_CPSR_V_BIT : 0u);
}

void arm_set_nzcv_sub(uint32_t a, uint32_t b, uint32_t result) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu) {
        return;
    }
    const uint32_t borrow = (a < b);
    const uint32_t overflow = ((a ^ b) & (a ^ result)) >> 31;
    arm_set_nz(result);
    cpu->cpsr = (cpu->cpsr & ~(DQ_CPSR_C_BIT | DQ_CPSR_V_BIT)) |
                (borrow ? 0u : DQ_CPSR_C_BIT) |
                (overflow ? DQ_CPSR_V_BIT : 0u);
}

void arm_set_nzcv_sbc(uint32_t a, uint32_t b, uint32_t c_in, uint32_t result) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu) {
        return;
    }
    const uint64_t rhs = (uint64_t)b + (c_in ? 0u : 1u);
    const uint32_t carry = (uint64_t)a >= rhs;
    const uint32_t overflow = ((a ^ b) & (a ^ result)) >> 31;
    arm_set_nz(result);
    cpu->cpsr = (cpu->cpsr & ~(DQ_CPSR_C_BIT | DQ_CPSR_V_BIT)) |
                (carry ? DQ_CPSR_C_BIT : 0u) |
                (overflow ? DQ_CPSR_V_BIT : 0u);
}

uint32_t arm_shift_lsl(uint32_t value, uint32_t amount, int set_carry) {
    (void)set_carry;
    return amount >= 32u ? 0u : (value << amount);
}

uint32_t arm_shift_lsr(uint32_t value, uint32_t amount, int set_carry) {
    (void)set_carry;
    return amount >= 32u ? 0u : (value >> amount);
}

uint32_t arm_shift_asr(uint32_t value, uint32_t amount, int set_carry) {
    (void)set_carry;
    if (amount >= 32u) {
        return (value & 0x80000000u) ? 0xFFFFFFFFu : 0u;
    }
    if (amount == 0u) {
        return value;
    }
    return (uint32_t)((int32_t)value >> amount);
}

uint32_t arm_shift_ror(uint32_t value, uint32_t amount, int set_carry) {
    (void)set_carry;
    amount &= 31u;
    if (amount == 0u) {
        return value;
    }
    return (value >> amount) | (value << (32u - amount));
}

uint32_t runtime_clz(uint32_t value) {
    if (value == 0u) {
        return 32u;
    }
    uint32_t count = 0;
    while ((value & 0x80000000u) == 0u) {
        value <<= 1;
        count++;
    }
    return count;
}
