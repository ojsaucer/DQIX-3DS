/* M2 bridge: the runtime a generated ndsrecomp bank calls into.
 *
 * The module is libctru-free and knows nothing about generated types. A bank is
 * registered as a lookup callback over its emitted dispatch table, and the CPU
 * is supplied by the caller, so the same storage can be the generated
 * `ArmCpuState g_cpu` (see cpu_abi.h) without a copy or a synchronization
 * boundary.
 *
 * Semantics are the reference runtime's, not the CTR-016 harness shim's:
 * runtime_dispatch_with_exchange() sets or clears CPSR.T from target PC bit 0
 * before resolving, and a miss records a fault and stops the slice rather than
 * returning silently.
 *
 * Not modeled: instruction decode, IRQ/FIQ entry and timing, DMA/VRAM, overlay
 * paging, coprocessors, and any performance claim.
 */
#ifndef DQIX3DS_GENERATED_RUNTIME_H
#define DQIX3DS_GENERATED_RUNTIME_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_RUNTIME_RETURN_STACK_DEPTH 16384u
#define DQ_RUNTIME_MAX_DISPATCH_DEPTH 512u

typedef enum dq_runtime_fault {
    DQ_RUNTIME_FAULT_NONE = 0,
    DQ_RUNTIME_FAULT_BUS,
    DQ_RUNTIME_FAULT_DISPATCH,
    DQ_RUNTIME_FAULT_UNIMPLEMENTED,
    DQ_RUNTIME_FAULT_RETURN_STACK,
    DQ_RUNTIME_FAULT_STOP
} dq_runtime_fault;

/* Resolves one guest target through the bank's emitted table. `addr` has bit 0
 * cleared; `thumb` is the resolved instruction-set bit. On success writes the
 * generated body to *out_fn and returns true. */
typedef bool (*dq_bank_lookup_fn)(void *context, uint32_t addr, unsigned thumb,
                                  void (**out_fn)(void));

typedef struct dq_generated_bank {
    const char *id;
    dq_bank_lookup_fn lookup;
    void *context;
    unsigned count;
} dq_generated_bank;

typedef struct dq_runtime {
    dq_guest_cpu *cpu;
    dq_bus *bus;
    const dq_generated_bank *bank;

    uint32_t return_stack[DQ_RUNTIME_RETURN_STACK_DEPTH];
    unsigned return_depth;

    uint32_t insn_budget;
    uint32_t insns;

    bool stop_requested;
    /* Recorded at the failing access. A generated body keeps running to its next
     * yield point, so R0-R15 after a fault are not the fault-point registers;
     * diagnostics must read these fields instead. */
    dq_runtime_fault fault;
    uint32_t fault_pc;
    uint32_t fault_addr;
    unsigned fault_width;
    bool fault_write;

    unsigned depth;
    unsigned dispatches;
    unsigned misses;
    unsigned pushes;
    unsigned returns;
    unsigned cancelled;
    unsigned overflows;
    unsigned exchanges;
} dq_runtime;

/* Binds a caller-owned CPU state and bus. Both must outlive the runtime. The
 * CPU pointer is normally `dq_cpu_bind(&g_cpu)` so generated code and the
 * runtime share one object. */
bool dq_runtime_init(dq_runtime *rt, dq_guest_cpu *cpu, dq_bus *bus);

/* One bank for the first bridge. Rejects a NULL bank, a zero count, a missing
 * lookup, and a second registration. */
bool dq_runtime_register_bank(dq_runtime *rt, const dq_generated_bank *bank);
void dq_runtime_unregister_bank(dq_runtime *rt);

/* Guest reset contract (Supervisor/ARM, IRQ/FIQ disabled), empty return stack,
 * cleared faults and counters. Keeps the registered bank. Does not invent a
 * stack pointer or an entry PC. */
void dq_runtime_reset(dq_runtime *rt);

/* Zero means no budget. Counted instructions are supplied by the generated-code
 * shim because the bank increments its own counter. */
void dq_runtime_set_instruction_budget(dq_runtime *rt, uint32_t insns);

/* Makes `rt` the active runtime for the ABI helpers below, then dispatches one
 * entry with exchange semantics. Returns true when the entry ran and no fault
 * or stop was recorded. */
bool dq_runtime_enter(dq_runtime *rt, uint32_t pc);

/* Generated-code dispatch. `exchange` applies CPSR.T from PC bit 0. */
void dq_runtime_dispatch(dq_runtime *rt, uint32_t pc, bool exchange);

void dq_runtime_call_push(dq_runtime *rt, uint32_t return_pc);
bool dq_runtime_call_should_return(dq_runtime *rt, uint32_t target_pc);
void dq_runtime_call_cancel(dq_runtime *rt, uint32_t return_pc);

/* Recorded by the bus shim; stops the slice without fabricating a value. */
void dq_runtime_bus_fault(dq_runtime *rt, uint32_t address, unsigned width,
                          bool write);

/* A generated owner received a PC for which it has no resume label. */
void dq_runtime_dispatch_fault(dq_runtime *rt, uint32_t pc);

void dq_runtime_request_stop(dq_runtime *rt);
bool dq_runtime_stopped(const dq_runtime *rt);
bool dq_runtime_should_yield(const dq_runtime *rt);

/* The runtime currently driving generated code, or NULL. The ABI helpers take
 * no context argument, so generated code relies on this single active runtime. */
dq_runtime *dq_runtime_active(void);
dq_guest_cpu *dq_runtime_active_cpu(void);

/* Generated-code flag/shift helpers. These are the exact ABI symbol names; they
 * operate on the active runtime's CPU and are inert (no state change) when
 * there is none, so a mis-ordered harness fails visibly rather than corrupting
 * an unrelated object. */
int arm_cond_passes(unsigned condition);
void arm_set_nz(uint32_t result);
void arm_set_nzc_logic(uint32_t result, uint32_t shifter_carry);
void arm_set_nzcv_add(uint32_t a, uint32_t b, uint32_t result);
void arm_set_nzcv_adc(uint32_t a, uint32_t b, uint32_t c_in, uint32_t result);
void arm_set_nzcv_sub(uint32_t a, uint32_t b, uint32_t result);
void arm_set_nzcv_sbc(uint32_t a, uint32_t b, uint32_t c_in, uint32_t result);
uint32_t arm_shift_lsl(uint32_t value, uint32_t amount, int set_carry);
uint32_t arm_shift_lsr(uint32_t value, uint32_t amount, int set_carry);
uint32_t arm_shift_asr(uint32_t value, uint32_t amount, int set_carry);
uint32_t arm_shift_ror(uint32_t value, uint32_t amount, int set_carry);
uint32_t runtime_clz(uint32_t value);

/* ndsrecomp runtime ABI helpers called by the reset path. `mask` is the MSR
 * field selector (bit 0 = c, 1 = x, 2 = s, 3 = f); User mode can only change
 * the flags byte. CP15 cache maintenance (CRn 7) is a documented no-op because
 * that cache is not modeled and cannot change game-visible bytes; any other
 * CP15 access would reconfigure a memory map this runtime does not have and
 * records DQ_RUNTIME_FAULT_UNIMPLEMENTED instead of pretending it worked. */
void runtime_msr_cpsr(uint32_t value, uint32_t mask);
void runtime_coproc_write(uint32_t cp_num, uint32_t op1, uint32_t crn,
                          uint32_t crm, uint32_t op2, uint32_t value);
uint32_t runtime_coproc_read(uint32_t cp_num, uint32_t op1, uint32_t crn,
                             uint32_t crm, uint32_t op2);
void runtime_exception_return(uint32_t new_pc);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_GENERATED_RUNTIME_H */
