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
#include "dqix3ds/guest_interp.h"
#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_RUNTIME_RETURN_STACK_DEPTH 16384u
#define DQ_RUNTIME_MAX_DISPATCH_DEPTH 512u
/* The ARM9 bank plus the one overlay bank being replayed fit here, with room
 * for the next overlays. The registry is a fixed array: a bank is a link-time
 * object, never allocated, so the count cannot grow behind a caller's back. */
#define DQ_RUNTIME_MAX_BANKS 8u

typedef enum dq_runtime_fault {
    DQ_RUNTIME_FAULT_NONE = 0,
    DQ_RUNTIME_FAULT_BUS,
    DQ_RUNTIME_FAULT_DISPATCH,
    DQ_RUNTIME_FAULT_UNIMPLEMENTED,
    DQ_RUNTIME_FAULT_RETURN_STACK,
    DQ_RUNTIME_FAULT_STOP
} dq_runtime_fault;

/* Stable, machine-parsable name for logs and reports ("none", "bus",
 * "dispatch", "unimplemented", "return-stack", "stop", "unknown"). Never
 * contains a space or punctuation, so a captured line can be grepped. */
const char *dq_runtime_fault_str(dq_runtime_fault fault);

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
    /* The bank `dq_runtime_enter` starts in and the one a cross-bank call
     * prefers; NULL until the first registration selects one. */
    const dq_generated_bank *bank;
    const dq_generated_bank *banks[DQ_RUNTIME_MAX_BANKS];
    unsigned bank_count;
    /* Dispatches each registered bank answered, indexed like `banks`. A bank
     * that never resolved a target stays 0, so "both banks ran" is read off
     * the report instead of inferred from an absence of faults (CTR-203). */
    uint32_t bank_hits[DQ_RUNTIME_MAX_BANKS];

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
    /* Class name a refusal named (`interp->detail` for the interpreter
     * fallback, e.g. "block-transfer"), borrowed and static; NULL when no
     * refusal named one. */
    const char *fault_detail;

    /* IntrWait (BIOS SWI 5): a halt, not a spin. `wait_flags` is R1, `wait_pc`
     * the instruction after the SWI and `wait_discard` R0. While waiting the
     * guest retires nothing; the delivery point clears a matching IF bit when
     * discard is set, restores IME and resumes at `wait_pc` (CTR-277). */
    bool waiting;
    bool wait_discard;
    uint32_t wait_flags;
    uint32_t wait_pc;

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

/* Bank registration. A bank is identified by its `id` (a link-time string,
 * never a table of hard-coded addresses), so an overlay bank can sit beside
 * the ARM9 bank in one binary. The first accepted bank becomes active. */
typedef enum dq_bank_register_result {
    DQ_BANK_ACCEPTED = 0,
    DQ_BANK_NULL_RUNTIME,
    DQ_BANK_NULL_BANK,
    DQ_BANK_MISSING_ID,
    DQ_BANK_MISSING_LOOKUP,
    DQ_BANK_EMPTY,
    DQ_BANK_DUPLICATE_ID,
    DQ_BANK_FULL
} dq_bank_register_result;

/* Stable, machine-parsable name ("accepted", "duplicate-id", ...): no space
 * or punctuation, so a captured line can be grepped. */
const char *dq_bank_register_result_str(dq_bank_register_result result);

/* Registers one bank. A rejected registration changes nothing and never
 * replaces an existing bank. For DQ_BANK_DUPLICATE_ID, `*refused` (optional)
 * receives the conflicting id, borrowed from the rejected bank, so the caller
 * can name which bank is already registered instead of guessing; on every
 * other result it is set to NULL. */
dq_bank_register_result
dq_runtime_register_bank_ex(dq_runtime *rt, const dq_generated_bank *bank,
                             const char **refused);

/* Shorthand: true only for DQ_BANK_ACCEPTED. */
bool dq_runtime_register_bank(dq_runtime *rt, const dq_generated_bank *bank);

/* Starts an IntrWait halt: the guest asked for `flags` and will resume at
 * `return_pc` when a matching request arrives. The runtime does not block; the
 * caller's step loop owns time and delivery (CTR-277). */
void dq_runtime_begin_wait(dq_runtime *rt, uint32_t flags, uint32_t discard,
                           uint32_t return_pc);

/* True while the guest is halted in an IntrWait. */
bool dq_runtime_waiting(const dq_runtime *rt);

/* Makes a registered bank active by id; false for an unknown or NULL id.
 * Dispatch resolves the active bank first, then every other registered bank,
 * so an ARM9 body can call into a loaded overlay and vice versa. */
bool dq_runtime_select_bank(dq_runtime *rt, const char *id);
const dq_generated_bank *dq_runtime_active_bank(const dq_runtime *rt);
unsigned dq_runtime_bank_count(const dq_runtime *rt);

/* Removes the active bank and makes the next registered one active; nothing
 * else uses a selected bank, so this is the unregister the shutdown path
 * needs. */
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

/* Interpreter fallback for an entry no registered bank covers — the
 * reset-entry path, because no generated bank contains the crt0. A caller
 * opts in per bounded run; nothing enables the fallback globally, and
 * `dq_interp_default_enabled()` stays false. The run starts at `pc` in ARM
 * state (bit 0 set records "thumb" and stops before any instruction),
 * executes at most `budget` instructions through `interp` (budget 0 is a
 * refusal), and hands control back to generated execution as soon as the
 * next guest PC is covered by a registered bank.
 *
 * On the first stop the runtime records the reason and PC:
 *   - DQ_RUNTIME_FAULT_UNIMPLEMENTED at the refused instruction PC, with
 *     `fault_detail` naming the class ("extra-load-store", …);
 *   - DQ_RUNTIME_FAULT_BUS with `fault_addr`/`fault_width`/`fault_write`
 *     from the refused access — the result, never a guessed device;
 *   - DQ_RUNTIME_FAULT_STOP when the interpreter reached its `stop_pc` or
 *     the instruction budget ran out.
 *
 * The interpreter counts the instructions it executed in `interp->executed`,
 * which accumulates over the interpreter's lifetime; this entry does not
 * touch `rt->insns` (the generated-code shim's counter). */
bool dq_runtime_enter_interpreted(dq_runtime *rt, dq_interp *interp,
                                  uint32_t pc, uint32_t budget);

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

/* Records DQ_RUNTIME_FAULT_UNIMPLEMENTED at `pc` and stops the slice. Used by
 * the runtime ABI (src/core/runtime_abi.c) where the bridge has no model at
 * all, e.g. ARM7 cycle timing: a named gap, never a plausible value. */
void dq_runtime_note_unimplemented(dq_runtime *rt, uint32_t pc);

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
/* CDP: the coprocessor acts and no ARM register changes, so nothing is
 * returned. No CDP-capable coprocessor is modelled, so a banked CDP records
 * DQ_RUNTIME_FAULT_UNIMPLEMENTED instead of being dropped. */
void runtime_coproc_cdp(uint32_t cp_num, uint32_t op1, uint32_t crn,
                        uint32_t crm, uint32_t op2);
void runtime_exception_return(uint32_t new_pc);

/* MSR/MRS SPSR and LDM/STM-with-S. `mask` is the same byte selector as
 * runtime_msr_cpsr. User and System have no SPSR: the read is zero and the
 * write is ignored. The user-register form addresses the User bank while the
 * CPU stays in its current mode (r8-r12 are the user bank only in FIQ). */
uint32_t runtime_mrs_spsr(void);
void runtime_msr_spsr(uint32_t value, uint32_t mask);
uint32_t runtime_read_user_reg(uint32_t reg);
void runtime_write_user_reg(uint32_t reg, uint32_t value);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_GENERATED_RUNTIME_H */
