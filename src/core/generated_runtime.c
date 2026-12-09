#include "dqix3ds/generated_runtime.h"

#include <string.h>

#include "dqix3ds/cp15.h"

#include "runtime_internal.h"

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

/* The reset-entry fallback (src/core/reset_entry.c) records through this
 * wrapper, so it follows the rule above instead of a second copy of it. */
void dq_bridge_record_fault(dq_runtime *rt, dq_runtime_fault fault,
                            uint32_t pc) {
    if (rt) {
        record_fault(rt, fault, pc);
    }
}

void dq_bridge_set_active(dq_runtime *rt) {
    g_active_runtime = rt;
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

/* Byte compare, not strcmp: the bridge's ARM link must leave no undefined
 * symbol beyond the documented newlib ones, and strcmp is not on that list. */
static bool same_bank_id(const char *a, const char *b) {
    if (a == NULL || b == NULL) {
        return false;
    }
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

const char *dq_bank_register_result_str(dq_bank_register_result result) {
    switch (result) {
    case DQ_BANK_ACCEPTED: return "accepted";
    case DQ_BANK_NULL_RUNTIME: return "null-runtime";
    case DQ_BANK_NULL_BANK: return "null-bank";
    case DQ_BANK_MISSING_ID: return "missing-id";
    case DQ_BANK_MISSING_LOOKUP: return "missing-lookup";
    case DQ_BANK_EMPTY: return "empty";
    case DQ_BANK_DUPLICATE_ID: return "duplicate-id";
    case DQ_BANK_FULL: break;
    }
    return "full";
}

dq_bank_register_result
dq_runtime_register_bank_ex(dq_runtime *rt, const dq_generated_bank *bank,
                             const char **refused) {
    if (refused) {
        *refused = NULL;
    }
    if (!rt) {
        return DQ_BANK_NULL_RUNTIME;
    }
    if (!bank) {
        return DQ_BANK_NULL_BANK;
    }
    if (bank->id == NULL || bank->id[0] == '\0') {
        return DQ_BANK_MISSING_ID;
    }
    if (bank->lookup == NULL) {
        return DQ_BANK_MISSING_LOOKUP;
    }
    if (bank->count == 0u) {
        return DQ_BANK_EMPTY;
    }
    for (unsigned i = 0; i < rt->bank_count; ++i) {
        if (same_bank_id(rt->banks[i]->id, bank->id)) {
            if (refused) {
                *refused = bank->id;
            }
            return DQ_BANK_DUPLICATE_ID;
        }
    }
    if (rt->bank_count >= DQ_RUNTIME_MAX_BANKS) {
        return DQ_BANK_FULL;
    }
    rt->banks[rt->bank_count++] = bank;
    if (!rt->bank) {
        rt->bank = bank;
    }
    return DQ_BANK_ACCEPTED;
}

bool dq_runtime_register_bank(dq_runtime *rt, const dq_generated_bank *bank) {
    return dq_runtime_register_bank_ex(rt, bank, NULL) == DQ_BANK_ACCEPTED;
}

void dq_runtime_begin_wait(dq_runtime *rt, uint32_t flags, uint32_t discard,
                           uint32_t return_pc) {
    if (rt == NULL) {
        return;
    }
    rt->waiting = true;
    rt->wait_discard = discard != 0u;
    rt->wait_flags = flags;
    rt->wait_pc = return_pc & ~1u;
}

bool dq_runtime_waiting(const dq_runtime *rt) {
    return rt != NULL && rt->waiting;
}

bool dq_runtime_select_bank(dq_runtime *rt, const char *id) {
    if (!rt || id == NULL) {
        return false;
    }
    for (unsigned i = 0; i < rt->bank_count; ++i) {
        if (same_bank_id(rt->banks[i]->id, id)) {
            rt->bank = rt->banks[i];
            return true;
        }
    }
    return false;
}

const dq_generated_bank *dq_runtime_active_bank(const dq_runtime *rt) {
    return rt ? rt->bank : NULL;
}

unsigned dq_runtime_bank_count(const dq_runtime *rt) {
    return rt ? rt->bank_count : 0u;
}

void dq_runtime_unregister_bank(dq_runtime *rt) {
    if (!rt) {
        return;
    }
    for (unsigned i = 0; i < rt->bank_count; ++i) {
        if (rt->banks[i] != rt->bank) {
            continue;
        }
        for (unsigned j = i + 1; j < rt->bank_count; ++j) {
            rt->banks[j - 1] = rt->banks[j];
        }
        /* The counters are indexed like `banks`; keep them aligned so a
         * hit never lands on the wrong id. */
        for (unsigned j = i + 1; j < rt->bank_count; ++j) {
            rt->bank_hits[j - 1] = rt->bank_hits[j];
        }
        rt->bank_hits[rt->bank_count - 1u] = 0u;
        rt->banks[--rt->bank_count] = NULL;
        break;
    }
    rt->bank = rt->bank_count != 0u ? rt->banks[0] : NULL;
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
    rt->waiting = false;
    rt->wait_discard = false;
    rt->wait_flags = 0u;
    rt->wait_pc = 0u;
    rt->stop_requested = false;
    rt->fault = DQ_RUNTIME_FAULT_NONE;
    rt->fault_pc = 0;
    rt->fault_addr = 0;
    rt->fault_width = 0;
    rt->fault_write = false;
    rt->fault_detail = NULL;
    rt->depth = 0;
    rt->dispatches = 0;
    for (unsigned i = 0; i < DQ_RUNTIME_MAX_BANKS; ++i) {
        rt->bank_hits[i] = 0u;
    }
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
    rt->fault_detail = NULL;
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
    /* The active bank answers first (the common case, and the only case with
     * one bank); then every other registered bank, so a body in the ARM9
     * bank can call into a loaded overlay and a body in the overlay can call
     * back. Registration order is link order, so the search is
     * deterministic. */
    const dq_generated_bank *active = rt->bank;
    unsigned hit = 0u;
    for (unsigned i = 0; i < rt->bank_count; ++i) {
        if (rt->banks[i] == active) {
            hit = i;
            break;
        }
    }
    bool resolved = active->lookup(active->context, addr, thumb, &fn) && fn;
    for (unsigned i = 0; i < rt->bank_count && !resolved; ++i) {
        const dq_generated_bank *bank = rt->banks[i];
        if (bank == active) {
            continue;
        }
        resolved = bank->lookup(bank->context, addr, thumb, &fn) && fn;
        if (resolved) {
            hit = i;
        }
    }
    if (!resolved) {
        rt->misses++;
        record_fault(rt, DQ_RUNTIME_FAULT_DISPATCH, pc);
        return;
    }

    rt->cpu->r[15] = addr;
    rt->dispatches++;
    if (hit < DQ_RUNTIME_MAX_BANKS) {
        rt->bank_hits[hit]++;
    }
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

void dq_runtime_note_unimplemented(dq_runtime *rt, uint32_t pc) {
    if (rt) {
        record_fault(rt, DQ_RUNTIME_FAULT_UNIMPLEMENTED, pc);
    }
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

static uint32_t msr_byte_mask(uint32_t mask) {
    uint32_t bytes = 0u;
    if (mask & 1u) {
        bytes |= 0x000000FFu;
    }
    if (mask & 2u) {
        bytes |= 0x0000FF00u;
    }
    if (mask & 4u) {
        bytes |= 0x00FF0000u;
    }
    if (mask & 8u) {
        bytes |= 0xFF000000u;
    }
    return bytes;
}

void runtime_msr_cpsr(uint32_t value, uint32_t mask) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu || !dq_cpu_is_initialized(cpu)) {
        return;
    }
    uint32_t bytes = msr_byte_mask(mask);
    if ((cpu->cpsr & DQ_CPSR_MODE_MASK) == (uint32_t)DQ_CPU_MODE_USER) {
        bytes &= 0xFF000000u;
    }
    if (bytes == 0u) {
        return;
    }
    const uint32_t merged = (cpu->cpsr & ~bytes) | (value & bytes);
    if ((merged & DQ_CPSR_MODE_MASK) == (cpu->cpsr & DQ_CPSR_MODE_MASK)) {
        cpu->cpsr = merged;
        return;
    }
    /* A mode change swaps R13/R14 between banks; User and System share one. */
    if (!dq_cpu_set_cpsr(cpu, merged) && g_active_runtime) {
        record_fault(g_active_runtime, DQ_RUNTIME_FAULT_UNIMPLEMENTED,
                     cpu->r[15]);
    }
}

void runtime_coproc_write(uint32_t cp_num, uint32_t op1, uint32_t crn,
                          uint32_t crm, uint32_t op2, uint32_t value) {
    dq_runtime *rt = g_active_runtime;
    if (!rt) {
        return;
    }
    /* CRn 7 is cache maintenance (clean/invalidate by MVA). The recompiled
     * code runs against this runtime's own memory, so there is no DS cache
     * line to maintain and no game-visible byte changes: documented no-op.
     * A registered CP15 resolver answers CRn 7 instead, so the interpreter
     * and this helper ask the same resolver (its contract is that no-op). */
    if (cp_num == 15u && crn == 7u && dq_cp15_resolver_get() == NULL) {
        return;
    }
    dq_cp15_access access;
    access.kind = DQ_CP15_WRITE;
    access.cp = cp_num;
    access.op1 = op1;
    access.crn = crn;
    access.crm = crm;
    access.op2 = op2;
    access.reg = 0u;
    const char *detail = NULL;
    if (dq_cp15_write(&access, value, &detail) == DQ_CP15_OK) {
        return;
    }
    record_fault(rt, DQ_RUNTIME_FAULT_UNIMPLEMENTED,
                 rt->cpu ? rt->cpu->r[15] : 0u);
}

uint32_t runtime_coproc_read(uint32_t cp_num, uint32_t op1, uint32_t crn,
                             uint32_t crm, uint32_t op2) {
    dq_runtime *rt = g_active_runtime;
    if (!rt) {
        return 0u;
    }
    /* As above: CRn 7 only reports cache-maintenance status, and a
     * registered resolver answers it instead. */
    if (cp_num == 15u && crn == 7u && dq_cp15_resolver_get() == NULL) {
        return 0u;
    }
    dq_cp15_access access;
    access.kind = DQ_CP15_READ;
    access.cp = cp_num;
    access.op1 = op1;
    access.crn = crn;
    access.crm = crm;
    access.op2 = op2;
    access.reg = 0u;
    uint32_t value = 0u;
    const char *detail = NULL;
    if (dq_cp15_read(&access, &value, &detail) == DQ_CP15_OK) {
        return value;
    }
    record_fault(rt, DQ_RUNTIME_FAULT_UNIMPLEMENTED,
                 rt->cpu ? rt->cpu->r[15] : 0u);
    return 0u;
}

/* CDP: a coprocessor performs the operation and no ARM register changes, so
 * the recompiled call has no result to return. This runtime models no
 * coprocessor with CDP side effects, and the DS's CP15 has no CDP form (cache
 * maintenance is MCR/MRC, handled above), so a banked CDP means the guest is
 * running code this runtime does not model: record the fault rather than drop
 * it. The last body of the reset closure, `0x020ED6C8`, contains one — that is
 * how this ABI slot came to be needed (CTR-260). */
void runtime_coproc_cdp(uint32_t cp_num, uint32_t op1, uint32_t crn,
                        uint32_t crm, uint32_t op2) {
    (void)cp_num;
    (void)op1;
    (void)crn;
    (void)crm;
    (void)op2;
    dq_runtime *rt = g_active_runtime;
    if (rt == NULL) {
        return;
    }
    record_fault(rt, DQ_RUNTIME_FAULT_UNIMPLEMENTED,
                 rt->cpu ? rt->cpu->r[15] : 0u);
}

/* MSR/MRS SPSR and the LDM/STM-with-S user-register form (CTR-200). No bank
 * body reached these three until the exact-size boundary patch let an
 * authoritative seed decode past its first branch; their semantics are the
 * ones the host twin (tools/ctr016/runtime_shim.c) compares against, which is
 * also what the ARM ARM says for each. */
static uint32_t spsr_byte_mask(uint32_t mask) {
    uint32_t bytes = 0u;
    if (mask & 1u) {
        bytes |= 0x000000FFu;
    }
    if (mask & 2u) {
        bytes |= 0x0000FF00u;
    }
    if (mask & 4u) {
        bytes |= 0x00FF0000u;
    }
    if (mask & 8u) {
        bytes |= 0xFF000000u;
    }
    return bytes;
}

uint32_t runtime_mrs_spsr(void) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu || !dq_cpu_is_initialized(cpu)) {
        return 0u;
    }
    const dq_cpu_mode mode = (dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK);
    uint32_t spsr = 0u;
    /* User and System have no SPSR; the instruction is undefined there, so it
     * reads as zero rather than inventing a register. */
    if (!dq_cpu_get_spsr(cpu, mode, &spsr)) {
        return 0u;
    }
    return spsr;
}

void runtime_msr_spsr(uint32_t value, uint32_t mask) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu || !dq_cpu_is_initialized(cpu)) {
        return;
    }
    const uint32_t bytes = spsr_byte_mask(mask);
    if (bytes == 0u) {
        return;
    }
    const dq_cpu_mode mode = (dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK);
    uint32_t spsr = 0u;
    if (!dq_cpu_get_spsr(cpu, mode, &spsr)) {
        return; /* User/System: no SPSR to write. */
    }
    (void)dq_cpu_set_spsr(cpu, mode, (spsr & ~bytes) | (value & bytes));
}

uint32_t runtime_read_user_reg(uint32_t reg) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu || !dq_cpu_is_initialized(cpu)) {
        return 0u;
    }
    reg &= 15u;
    if (reg < 8u || reg == 15u) {
        return cpu->r[reg];
    }
    const dq_cpu_mode mode = (dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK);
    if (reg < 13u) {
        return mode == DQ_CPU_MODE_FIQ ? cpu->r8_12_user[reg - 8u]
                                       : cpu->r[reg];
    }
    if (mode == DQ_CPU_MODE_USER || mode == DQ_CPU_MODE_SYSTEM) {
        return cpu->r[reg];
    }
    return reg == 13u ? cpu->banked_sp[DQ_CPU_BANK_USER]
                      : cpu->banked_lr[DQ_CPU_BANK_USER];
}

void runtime_write_user_reg(uint32_t reg, uint32_t value) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu || !dq_cpu_is_initialized(cpu)) {
        return;
    }
    reg &= 15u;
    if (reg < 8u || reg == 15u) {
        cpu->r[reg] = value;
        return;
    }
    const dq_cpu_mode mode = (dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK);
    if (reg < 13u) {
        /* r8-r12 are banked only in FIQ; elsewhere the user view is the
         * active one. */
        if (mode == DQ_CPU_MODE_FIQ) {
            cpu->r8_12_user[reg - 8u] = value;
        } else {
            cpu->r[reg] = value;
        }
        return;
    }
    if (mode == DQ_CPU_MODE_USER || mode == DQ_CPU_MODE_SYSTEM) {
        cpu->r[reg] = value;
    } else if (reg == 13u) {
        cpu->banked_sp[DQ_CPU_BANK_USER] = value;
    } else {
        cpu->banked_lr[DQ_CPU_BANK_USER] = value;
    }
}

void runtime_exception_return(uint32_t new_pc) {
    dq_guest_cpu *cpu = active_cpu();
    if (!cpu || !dq_cpu_is_initialized(cpu)) {
        return;
    }
    const dq_cpu_mode mode = (dq_cpu_mode)(cpu->cpsr & DQ_CPSR_MODE_MASK);
    if (mode == DQ_CPU_MODE_USER || mode == DQ_CPU_MODE_SYSTEM) {
        /* User/System have no SPSR; the exception-return form is
         * architecturally undefined there, so only PC is set. */
        cpu->r[15] = new_pc;
        return;
    }
    uint32_t spsr = 0u;
    if (!dq_cpu_get_spsr(cpu, mode, &spsr) ||
        !dq_cpu_set_cpsr(cpu, spsr)) {
        if (g_active_runtime) {
            record_fault(g_active_runtime, DQ_RUNTIME_FAULT_UNIMPLEMENTED,
                         new_pc);
        }
        return;
    }
    cpu->r[15] = new_pc;
}
