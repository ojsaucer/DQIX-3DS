/* Interpreter fallback for a guest PC outside a generated bank (default off).
 *
 * Why this exists: a generated bank ends at its edge, and overlay 30 cannot
 * continue past it honestly unless something executes the instructions the bank
 * does not contain. This module is the smallest honest subset: one ARM
 * instruction at a time on `dq_guest_cpu` and `dq_bus`, with exact register,
 * flag and memory effects.
 *
 * It is NOT a DS timing model, NOT cycle-accurate, and it never pretends an
 * instruction it does not implement was executed: every class outside the
 * subset is a named refusal that leaves the CPU and memory untouched. The
 * status is `implemented-unverified` (CTR-089): host tests only, no console,
 * no emulator, no hardware.
 *
 * Default off: nothing in the application calls it, there is no global switch,
 * and `dq_interp_default_enabled()` is false so a caller has to opt in
 * explicitly for one bounded run.
 *
 * Covered instruction classes (ARM state, bits 27-25 = 000/001/010/100/101
 * forms):
 *
 *   - data-processing immediate-form: AND, EOR, SUB, RSB, ADD, ADC, SBC,
 *     RSC, TST, TEQ, CMP, CMN, ORR, MOV, BIC, MVN, with immediate
 *     operand 2 and its rotate;
 *   - the same opcodes in register-form with an **immediate** shift
 *     (LSL/LSR/ASR/ROR, and RRX for ROR #0);
 *   - the same opcodes with a **register-specified** shift (LSL/LSR/ASR/ROR
 *     by another register's low byte): an amount of 0 leaves the value and C
 *     unchanged, LSR by 32 or more gives 0, ASR by 32 or more fills with
 *     the sign, ROR by a multiple of 32 keeps the value and takes C from
 *     bit 31, and RRX is only the immediate ROR #0. Rs = R15 and the
 *     encodings whose bit 7 is set (a multiply or an extra load/store
 *     shares those bits) are `register-shift` refusals. A **PC destination**
 *     is a branch, not a data write (the switch jump
 *     `addls pc,pc,r0,lsl #2` and `MOV pc,lr`): when the condition
 *     passed, the result becomes the next PC with interworking from bit 0,
 *     and the PC is read as the address + 8. An S-set PC write is `pc`, a
 *     register-specified shift with the PC as destination is
 *     `register-shift`, a Thumb target (bit 0 set) is `thumb-mode` and a
 *     target with bit 1 set (bit 0 clear) is `pc`.
 *     S writes NZCV as the opcode defines: the logical forms set C from the
 *     shifter and leave V,
 *     the arithmetic forms compute C and V from the operation, and
 *     ADC/SBC/RSC read the incoming C. TST/TEQ/CMP/CMN write no register
 *     and require S; MOV/MVN leave Rn at 0000;
 *   - CLZ (ARMv5TE, `cond 0001 0110 1111 Rd 1111 0001 Rm`): Rd receives 32
 *     for a zero operand, otherwise the number of leading zero bits; the
 *     flags are unchanged, and R15 as Rd or Rm is a `pc` refusal;
 *   - multiply: MUL, MLA and the long UMULL/UMLAL/SMULL/SMLAL forms. S sets
 *     N and Z; C and V are meaningless for a multiply on ARMv5, so they keep
 *     their previous values rather than a made-up flag;
 *   - PSR transfer: MRS (CPSR/SPSR) and MSR (register or immediate value,
 *     field mask). A mode change goes through the existing `dq_guest_cpu`
 *     bank container (`dq_cpu_set_cpsr`), and in User mode only the
 *     condition flags are writable, as the architecture specifies;
 *   - B, BL, BX and BLX (register): BX/BLX take the next state from bit
 *     0 of the target (1 = Thumb, 0 = ARM) and BLX writes LR first, as
 *     ARMv5 defines them. The exchange does not make Thumb code
 *     executable: a target with bit 0 set enters the Thumb state, which is
 *     refused by name (`thumb-mode`, not `thumb`); BX LR returning to the
 *     stop PC ends the run; an LDM whose register list holds the PC is the
 *     game's function return (below);
 *   - single word/byte load/store with an immediate offset: LDR, STR,
 *     LDRB, STRB, pre-indexed without writeback and post-indexed
 *     (`r,[r],#±off`, which writes the base back after the transfer),
 *     including PC-relative LDR (literal pool). A load into the base
 *     register wins over the post-indexed writeback, as ARMv5 specifies;
 *   - the same with a **register offset** (`r,[r,±r,shift]`): the offset
 *     register is shifted by an immediate (LSL/LSR/ASR/ROR; RRX does not
 *     exist in addressing, so ROR #0 rotates by 32 and leaves the value
 *     alone) and the flags are never touched. Pre-indexed (with or without
 *     writeback, `r,[r,r]!`) and post-indexed (which writes the base back)
 *     execute. The PC as base with a post-indexed access, a register
 *     offset of R15, and a store whose writeback targets its own base are
 *     UNPREDICTABLE and stay `pc` refusals; a **store** into the base the
 *     load also writes back keeps its refusal (a load has the defined
 *     answer above). An **odd** shift amount shares its bits 7-4 with the
 *     ARMv5TE media multiplies, so it stays the named
 *     `load-store-register-offset` refusal;
 *   - extra load/store: LDRH, STRH, LDRSB, LDRSH with an **immediate**
 *     offset or a **register** offset, pre-indexed with or without
 *     writeback and **post-indexed** (`r,[r],#±off`, which transfers at
 *     the base and then writes `base ± offset` back after a successful
 *     transfer; a load into the base keeps the loaded value), including a
 *     PC-relative base. The unprivileged LDRHT/STRHT form (P=0 with W=1) is
 *     a forced user-mode access with no privilege model here, so it keeps
 *     its `load-store-unprivileged` refusal. A halfword access to an odd
 *     address is
 *     UNPREDICTABLE on ARMv5, so it is refused as `unaligned` rather than
 *     rotated; a byte access is always aligned. A register offset of R15,
 *     a writeback whose offset register is the base, and a writeback into
 *     the transferred base register are UNPREDICTABLE and stay named
 *     refusals; the unprivileged forms stay refusals.
 *   - dual transfers (LDRD/STRD, ARMv5TE): two words with an immediate
 *     offset, pre-indexed with or without writeback and post-indexed (the
 *     base is written back after both transfers), including a PC-relative
 *     base (`ldrd r2,[pc,#4]`). LDRD is `1101` and STRD `1111` in bits
 *     7-4, and L (bit 20) clear is the only thing that tells them from
 *     LDRSB/LDRSH, so they are decoded by that bit rather than the
 *     halfword path, which would have read an LDRD as a byte store. An
 *     odd first register, a writeback into the transferred pair, an
 *     unaligned address and the P=0/W=1 form are UNPREDICTABLE on
 *     ARMv5 and are refused; a pair whose second register would be R15
 *     (`pc`) and a PC base with writeback are `pc` refusals; I=0 keeps
 *     the `extra-load-store-register-offset` refusal (there is no
 *     register-offset dual form). A bus refusal after the first word
 *     keeps that word, leaves the second register and the base
 *     unchanged, and names the failing access;
 *   - block transfer: LDMIA/LDMIB/LDMDA/LDMDB and STMIA/STMIB/STMDA/STMDB
 *     in the active bank, lowest-numbered register at the lowest address,
 *     with writeback. An **LDM whose list holds the PC is a function
 *     return**: the PC is loaded last, the base is written back before the
 *     branch, and an odd loaded value would switch state, which an LDM
 *     cannot do on ARMv5, so it is refused as `pc`. A block transfer is
 *     not atomic: a bus refusal names the failing access and keeps the
 *     transfers already made.
 *
 * Every UNPREDICTABLE or undefined form inside a covered class is refused
 * by name rather than guessed: a multiply or PSR transfer naming R15 is
 * `pc`; a long multiply whose halves are one register and an empty
 * block-transfer list are the class's own name; a block transfer with R15
 * as its base, an STM that writes the PC, an LDM whose loaded PC value is
 * odd, and an LDM that loads the PC with S set are `pc`; the `^`
 * user-register block form and a writeback to a base the transfer also
 * covers are `block-transfer`; a post-indexed load/store whose base is the PC is `pc`
 * (it would write the PC back); an S-set data-processing write to the PC,
 * its unaligned branch target (bit 1 set with bit 0 clear) and a Thumb
 * target are `pc` / `thumb-mode`; and an MSR with a zero field mask or an
 * SPSR access in User/System is `psr`.
 *
 * Everything else is `DQ_INTERP_FAULT_UNIMPLEMENTED` with the class name as
 * the detail: swap, coprocessor, undefined instruction, the Thumb state,
 * media/DSP,
 * register-specified shift, a load/store register offset with an odd shift
 * amount, a pre-indexed writeback in the immediate form, the unprivileged
 * LDRT/STRT form (P=0 with W=1, forced
 * user-mode access this CPU/bus cannot model), an extra
 * load/store register offset, an extra load/store form other than
 * LDRH/STRH/LDRSB/LDRSH and the dual transfers, unaligned halfword
 * access, and unaligned PC. A
 * comparison or test with S = 0 or a nonzero Rd field, and MOV/MVN with a
 * nonzero Rn, are `data-processing-opcode`: each is UNPREDICTABLE on
 * ARMv5 and is refused rather than executed with a guessed behaviour.
 *
 * A memory access the bus refuses is `DQ_INTERP_FAULT_BUS` and names the
 * access (`fault_addr`, `fault_width` and `fault_write`); a refused
 * instruction fetch names its own PC as a 4-byte read. No value is guessed
 * for a refused access.
 */
#ifndef DQIX3DS_GUEST_INTERP_H
#define DQIX3DS_GUEST_INTERP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/guest_irq.h"
#include "dqix3ds/memory.h"

/* The three instruction classes this subset implements. */
typedef enum dq_interp_class {
    DQ_INTERP_CLASS_DATA_PROCESSING = 0,
    DQ_INTERP_CLASS_BRANCH,
    DQ_INTERP_CLASS_LOAD_STORE,
    DQ_INTERP_CLASS_COUNT
} dq_interp_class;

/* Instruction classes it refuses by name. */
typedef enum dq_interp_unsupported {
    DQ_INTERP_UNSUPPORTED_MULTIPLY = 0,
    DQ_INTERP_UNSUPPORTED_BLOCK_TRANSFER,
    DQ_INTERP_UNSUPPORTED_PSR,
    DQ_INTERP_UNSUPPORTED_SWAP,
    DQ_INTERP_UNSUPPORTED_COPROCESSOR,
    DQ_INTERP_UNSUPPORTED_UNDEFINED,
    DQ_INTERP_UNSUPPORTED_THUMB,
    DQ_INTERP_UNSUPPORTED_MEDIA,
    DQ_INTERP_UNSUPPORTED_REGISTER_SHIFT,
    DQ_INTERP_UNSUPPORTED_LOAD_STORE_REGISTER_OFFSET,
    DQ_INTERP_UNSUPPORTED_LOAD_STORE_POST_INDEX,
    DQ_INTERP_UNSUPPORTED_LOAD_STORE_WRITEBACK,
    DQ_INTERP_UNSUPPORTED_LOAD_STORE_UNPRIVILEGED,
    DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE,
    DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE_REGISTER_OFFSET,
    DQ_INTERP_UNSUPPORTED_UNALIGNED,
    DQ_INTERP_UNSUPPORTED_DATA_PROCESSING_OPCODE,
    DQ_INTERP_UNSUPPORTED_PC,
    DQ_INTERP_UNSUPPORTED_SWI,
    DQ_INTERP_UNSUPPORTED_COUNT
} dq_interp_unsupported;

typedef enum dq_interp_result {
    /* One instruction executed; PC, flags and memory updated. */
    DQ_INTERP_OK = 0,
    /* The next PC is the stop PC (the bank edge). `dq_interp_run` returns
     * this before executing anything; `dq_interp_step` returns it after
     * executing a transfer that landed on the stop PC (for example BX LR),
     * so the stop then applies to the next step. */
    DQ_INTERP_STOP,
    /* The run's instruction budget ran out before the stop PC. */
    DQ_INTERP_BUDGET,
    /* An instruction class outside the subset: nothing was executed. */
    DQ_INTERP_FAULT_UNIMPLEMENTED,
    /* A memory access was refused by the bus: nothing was executed. */
    DQ_INTERP_FAULT_BUS,
} dq_interp_result;

typedef struct dq_interp {
    dq_guest_cpu *cpu;
    dq_bus *bus;
    /* Where the generated bank resumes: reaching it ends the run. */
    uint32_t stop_pc;
    /* Instructions actually executed by this interpreter. */
    uint32_t executed;
    /* Instructions the last `dq_interp_run` call executed: reset at that
     * call's start, so `DQ_INTERP_BUDGET` carries the step count the run
     * reached. `dq_interp_step` never changes it. */
    uint32_t run_executed;
    /* Address of the instruction a refusal names (0 when none). */
    uint32_t fault_pc;
    /* Static name of the refusal ("multiply", "bus", …), or NULL. */
    const char *detail;
    /* The access a bus refusal names: guest address, width in bytes (1, 2
     * or 4) and direction. All zero for any other result, and for the
     * instruction a successful step executed. A refused fetch names the PC
     * with width 4 and a read. */
    uint32_t fault_addr;
    unsigned fault_width;
    bool fault_write;
    /* Attached interrupt model (M3-002); NULL means no delivery, which is the
     * default and what every caller gets without `dq_interp_attach_irq`. */
    dq_guest_irq *irq;
    /* Exceptions `dq_interp_run` entered since init (diagnostic only). */
    uint32_t irq_entries;
} dq_interp;

/* Stable names: "ok", "stop", "budget", "unimplemented", "bus". */
const char *dq_interp_result_name(dq_interp_result result);

/* Names of the covered classes: "data-processing", "branch", "load-store". */
const char *dq_interp_class_name(dq_interp_class cls);

/* The refused class names, for coverage reporting and logs. */
const char *dq_interp_unsupported_name(dq_interp_unsupported which);

/* False: there is no global enable switch and the application does not call
 * the interpreter at all. A caller opts in per bounded run. */
bool dq_interp_default_enabled(void);

/* Binds an already initialized CPU and bus. Returns false (and leaves `it`
 * zeroed) for a NULL argument, a CPU whose mode is illegal, or a bus without
 * RAM attached. Nothing else is touched. */
bool dq_interp_init(dq_interp *it, dq_guest_cpu *cpu, dq_bus *bus);

/* Runs until the next PC is `stop_pc`, the budget is exhausted, or a
 * refusal. The budget is a caller-set step bound, never a hardware behaviour
 * or a 3DS value: budget 0 is a named refusal (`DQ_INTERP_BUDGET`), not a
 * silent no-op, and `run_executed` reports the steps this call executed (0
 * for budget 0, the steps before a refusal's instruction) so the budget
 * verdict carries the count it reached. A run that reaches `stop_pc` returns
 * `DQ_INTERP_STOP` even at its last step, and with a budget up to UINT32_MAX
 * it never returns `DQ_INTERP_BUDGET` on a bank that stops. */
dq_interp_result dq_interp_run(dq_interp *it, uint32_t budget);

/* Executes exactly one instruction. On a refusal the CPU, memory and
 * `executed` are unchanged and `fault_pc`/`detail` name the reason, with
 * one documented exception: a block transfer is not atomic, so a bus refusal
 * mid-transfer keeps the transfers it already made (never a later one) while
 * `executed` stays unchanged. A condition that fails is not a refusal: the
 * instruction is skipped as an executed instruction, as the architecture
 * does. */
dq_interp_result dq_interp_step(dq_interp *it);

/* Attaches the interrupt model (M3-002). At the top of each
 * `dq_interp_run` iteration — an instruction boundary, before the instruction
 * at PC executes — a request the model reports as deliverable is entered:
 * the handler word is read from DQ_GUEST_IRQ_HANDLER_PTR (0x027E3FFC, the
 * address the BIOS trampoline loads) and `dq_guest_irq_enter` builds the
 * exception state. An entered exception consumes no instruction budget, and
 * the next iteration executes the handler; nothing else about the run
 * changes. `irq == NULL` detaches. Returns false for a NULL interpreter.
 * `dq_interp_step` never delivers, so a caller stepping one instruction at a
 * time chooses its own boundary. */
bool dq_interp_attach_irq(dq_interp *it, dq_guest_irq *irq);

#endif /* DQIX3DS_GUEST_INTERP_H */
