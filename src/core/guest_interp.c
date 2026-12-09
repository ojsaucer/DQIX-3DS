#include "dqix3ds/guest_interp.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "dqix3ds/cp15.h"
#include "dqix3ds/guest_thumb.h"

/* Encodings below are from the ARM ARM (ARMv5/v6 A5 instruction set); the
 * subset and its refusals are documented in the header. */

static dq_interp_result refuse(dq_interp *it, uint32_t pc, const char *detail,
                               dq_interp_result result) {
    it->fault_pc = pc;
    it->detail = detail;
    return result;
}

/* Bus refusals name the access itself, so a caller can report the address,
 * width and direction instead of inventing a value for it. */
static dq_interp_result refuse_bus(dq_interp *it, uint32_t pc,
                                   uint32_t address, unsigned width,
                                   bool write) {
    it->fault_addr = address;
    it->fault_width = width;
    it->fault_write = write;
    return refuse(it, pc, "bus", DQ_INTERP_FAULT_BUS);
}

static uint32_t reg(const dq_guest_cpu *cpu, unsigned index) {
    return cpu->r[index & 0xFu];
}

static dq_interp_result exception_return(dq_interp *it, uint32_t pc,
                                         uint32_t target);

static bool cpu_ready(const dq_guest_cpu *cpu) {
    const unsigned mode = cpu->cpsr & DQ_CPSR_MODE_MASK;
    return mode != 0u;
}

bool dq_interp_default_enabled(void) { return false; }

bool dq_interp_attach_irq(dq_interp *it, dq_guest_irq *irq) {
    if (it == NULL) {
        return false;
    }
    it->irq = irq;
    return true;
}

const char *dq_interp_result_name(dq_interp_result result) {
    switch (result) {
    case DQ_INTERP_OK: return "ok";
    case DQ_INTERP_STOP: return "stop";
    case DQ_INTERP_BUDGET: return "budget";
    case DQ_INTERP_FAULT_UNIMPLEMENTED: return "unimplemented";
    case DQ_INTERP_FAULT_BUS: return "bus";
    }
    return "unknown";
}

const char *dq_interp_class_name(dq_interp_class cls) {
    switch (cls) {
    case DQ_INTERP_CLASS_DATA_PROCESSING: return "data-processing";
    case DQ_INTERP_CLASS_BRANCH: return "branch";
    case DQ_INTERP_CLASS_LOAD_STORE: return "load-store";
    case DQ_INTERP_CLASS_COUNT: break;
    }
    return "unknown";
}

const char *dq_interp_unsupported_name(dq_interp_unsupported which) {
    switch (which) {
    case DQ_INTERP_UNSUPPORTED_MULTIPLY: return "multiply";
    case DQ_INTERP_UNSUPPORTED_BLOCK_TRANSFER: return "block-transfer";
    case DQ_INTERP_UNSUPPORTED_PSR: return "psr";
    case DQ_INTERP_UNSUPPORTED_SWAP: return "swap";
    case DQ_INTERP_UNSUPPORTED_COPROCESSOR: return "coprocessor";
    case DQ_INTERP_UNSUPPORTED_UNDEFINED: return "undefined";
    case DQ_INTERP_UNSUPPORTED_THUMB: return "thumb-mode";
    case DQ_INTERP_UNSUPPORTED_MEDIA: return "media";
    case DQ_INTERP_UNSUPPORTED_REGISTER_SHIFT: return "register-shift";
    case DQ_INTERP_UNSUPPORTED_LOAD_STORE_REGISTER_OFFSET:
        return "load-store-register-offset";
    case DQ_INTERP_UNSUPPORTED_LOAD_STORE_POST_INDEX:
        return "load-store-post-index";
    case DQ_INTERP_UNSUPPORTED_LOAD_STORE_WRITEBACK:
        return "load-store-writeback";
    case DQ_INTERP_UNSUPPORTED_LOAD_STORE_UNPRIVILEGED:
        return "load-store-unprivileged";
    case DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE: return "extra-load-store";
    case DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE_REGISTER_OFFSET:
        return "extra-load-store-register-offset";
    case DQ_INTERP_UNSUPPORTED_UNALIGNED: return "unaligned";
    case DQ_INTERP_UNSUPPORTED_DATA_PROCESSING_OPCODE:
        return "data-processing-opcode";
    case DQ_INTERP_UNSUPPORTED_PC: return "pc";
    case DQ_INTERP_UNSUPPORTED_SWI: return "swi";
    case DQ_INTERP_UNSUPPORTED_COUNT: break;
    }
    return "unknown";
}

bool dq_interp_init(dq_interp *it, dq_guest_cpu *cpu, dq_bus *bus) {
    if (it == NULL) {
        return false;
    }
    memset(it, 0, sizeof *it);
    if (cpu == NULL || bus == NULL || !cpu_ready(cpu)) {
        return false;
    }
    it->cpu = cpu;
    it->bus = bus;
    return true;
}

/* --- shifter -------------------------------------------------------------- */

/* Immediate shifter: `type` is bits 6-5 (0 LSL, 1 LSR, 2 ASR, 3 ROR), `amount`
 * is bits 11-7. LSR #0 and ASR #0 encode shifts by 32 and ROR #0 encodes
 * RRX; RRX rotates right through the incoming carry, which `carry` holds on
 * entry and replaces with the shifted-out bit. */
static bool shift_immediate(uint32_t value, unsigned type, unsigned amount,
                            uint32_t *out, bool *carry) {
    unsigned shift = amount;
    switch (type) {
    case 0: /* LSL */
        if (shift == 0) {
            *out = value;
            return true;
        }
        *carry = (shift <= 32u) ? ((value >> (32u - shift)) & 1u) != 0u
                               : false;
        *out = shift >= 32u ? 0u : value << shift;
        return true;
    case 1: /* LSR */
        if (shift == 0) {
            shift = 32;
        }
        *carry = shift <= 32u ? ((value >> (shift - 1u)) & 1u) != 0u : false;
        *out = shift >= 32u ? 0u : value >> shift;
        return true;
    case 2: /* ASR */
        if (shift == 0) {
            shift = 32;
        }
        if (shift >= 32u) {
            *out = (value & 0x80000000u) ? 0xFFFFFFFFu : 0u;
            *carry = (value & 0x80000000u) != 0u;
        } else {
            *out = (uint32_t)((int32_t)value >> shift);
            *carry = ((value >> (shift - 1u)) & 1u) != 0u;
        }
        return true;
    case 3: /* ROR; #0 is RRX, a rotate right through the carry */
        if (shift == 0) {
            *out = (*carry ? 0x80000000u : 0u) | (value >> 1);
            *carry = (value & 1u) != 0u;
            return true;
        }
        *carry = ((value >> (shift - 1u)) & 1u) != 0u;
        *out = (value >> shift) | (value << (32u - shift));
        return true;
    }
    return false;
}

/* Register-specified shifter: bits 11-8 name Rs and Rm is the value. ARMv5:
 * an amount of 0 leaves the value and C unchanged; LSL by 32 gives 0 with C
 * from bit 0 and by more than 32 gives 0 with C = 0; LSR by 32 gives 0 with
 * C from bit 31 and by more gives 0 with C = 0; ASR by 32 or more fills
 * with the sign and takes C from bit 31; ROR by a multiple of 32 keeps the
 * value and takes C from bit 31. RRX exists only as an immediate ROR #0,
 * never from a register amount; Rs = R15 and bit 7 set (a multiply or an
 * extra load/store shares those bits) are refused rather than guessed. */
static bool shift_register(uint32_t value, unsigned type, unsigned amount,
                           uint32_t *out, bool *carry) {
    if (amount == 0u) {
        *out = value;
        return true;
    }
    switch (type) {
    case 0: /* LSL */
        if (amount < 32u) {
            *carry = ((value >> (32u - amount)) & 1u) != 0u;
            *out = value << amount;
        } else if (amount == 32u) {
            *carry = (value & 1u) != 0u;
            *out = 0u;
        } else {
            *carry = false;
            *out = 0u;
        }
        return true;
    case 1: /* LSR */
        if (amount < 32u) {
            *carry = ((value >> (amount - 1u)) & 1u) != 0u;
            *out = value >> amount;
        } else {
            *carry = amount == 32u && (value & 0x80000000u) != 0u;
            *out = 0u;
        }
        return true;
    case 2: /* ASR */
        if (amount < 32u) {
            *carry = ((value >> (amount - 1u)) & 1u) != 0u;
            *out = (uint32_t)((int32_t)value >> amount);
        } else {
            *carry = (value & 0x80000000u) != 0u;
            *out = (value & 0x80000000u) != 0u ? 0xFFFFFFFFu : 0u;
        }
        return true;
    case 3: { /* ROR */
        const unsigned rotate = amount & 31u;
        if (rotate == 0u) {
            *out = value;
            *carry = (value & 0x80000000u) != 0u;
            return true;
        }
        *out = (value >> rotate) | (value << (32u - rotate));
        *carry = ((value >> (rotate - 1u)) & 1u) != 0u;
        return true;
    }
    }
    return false;
}

static uint32_t rotate_right(uint32_t value, unsigned bits) {
    bits &= 31u;
    return bits == 0u ? value : (value >> bits) | (value << (32u - bits));
}

static void set_nz(dq_guest_cpu *cpu, uint32_t result) {
    uint32_t cpsr = cpu->cpsr & ~(DQ_CPSR_N_BIT | DQ_CPSR_Z_BIT);
    if ((result & 0x80000000u) != 0u) {
        cpsr |= DQ_CPSR_N_BIT;
    }
    if (result == 0u) {
        cpsr |= DQ_CPSR_Z_BIT;
    }
    cpu->cpsr = cpsr;
}

static void set_flag(dq_guest_cpu *cpu, uint32_t bit, bool on) {
    cpu->cpsr = on ? (cpu->cpsr | bit) : (cpu->cpsr & ~bit);
}

/* Flags for `a + b + carry_in`: C is the carry out of the 32-bit add and
 * V the signed overflow of that same add. */
static void set_add_flags(dq_guest_cpu *cpu, uint32_t a, uint32_t b,
                           uint32_t carry_in, uint32_t result) {
    const uint64_t wide = (uint64_t)a + (uint64_t)b + (uint64_t)carry_in;
    const uint32_t overflow = (a ^ result) & (b ^ result);
    set_nz(cpu, result);
    set_flag(cpu, DQ_CPSR_C_BIT, (wide >> 32) != 0u);
    set_flag(cpu, DQ_CPSR_V_BIT, (overflow & 0x80000000u) != 0u);
}

/* Flags for `a - b - 1 + carry_in`, i.e. `a + NOT(b) + carry_in`: C is set
 * when no borrow occurred and V is the signed overflow of the same add. */
static void set_sub_flags(dq_guest_cpu *cpu, uint32_t a, uint32_t b,
                           uint32_t carry_in, uint32_t result) {
    const uint32_t complement = ~b;
    const uint64_t wide = (uint64_t)a + (uint64_t)complement +
                          (uint64_t)carry_in;
    const uint32_t overflow = (a ^ result) & (complement ^ result);
    set_nz(cpu, result);
    set_flag(cpu, DQ_CPSR_C_BIT, (wide >> 32) != 0u);
    set_flag(cpu, DQ_CPSR_V_BIT, (overflow & 0x80000000u) != 0u);
}

/* --- data processing ------------------------------------------------------ */

typedef enum {
    OP_AND = 0, OP_EOR = 1, OP_SUB = 2, OP_RSB = 3,
    OP_ADD = 4, OP_ADC = 5, OP_SBC = 6, OP_RSC = 7,
    OP_TST = 8, OP_TEQ = 9, OP_CMP = 10, OP_CMN = 11,
    OP_ORR = 12, OP_MOV = 13, OP_BIC = 14, OP_MVN = 15
} dp_opcode;

/* Opcodes 1000-1011 are the comparison/test forms: they write no register
 * and require S. */
static bool dp_reads_only(unsigned opcode) {
    return opcode >= (unsigned)OP_TST && opcode <= (unsigned)OP_CMN;
}

static dq_interp_result data_processing(dq_interp *it, uint32_t insn,
                                        uint32_t pc) {
    dq_guest_cpu *cpu = it->cpu;
    const unsigned opcode = (insn >> 21) & 0xFu;
    const bool set_flags = ((insn >> 20) & 1u) != 0u;
    const unsigned rn = (insn >> 16) & 0xFu;
    const unsigned rd = (insn >> 12) & 0xFu;
    const bool immediate = ((insn >> 25) & 1u) != 0u;

    /* TST/TEQ/CMP/CMN write no register and require S; MOV/MVN leave Rn
     * at 0000. Any other form of those is UNPREDICTABLE on ARMv5, so it
     * is refused by name rather than executed with a guessed behaviour. */
    const bool reads_only = dp_reads_only(opcode);
    const bool writes = !reads_only;
    if (reads_only && (!set_flags || rd != 0u)) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_DATA_PROCESSING_OPCODE),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    /* A PC destination is a branch, not a data write (CTR-149): the result
     * is the next PC, with interworking from bit 0. An S-set PC write is
     * UNPREDICTABLE on ARMv5 (it would update the CPSR and branch), so it
     * keeps its named refusal. */
    const bool pc_destination = writes && rd == 15u;
    const bool pc_return = pc_destination && set_flags; /* movs pc / subs pc */
    if ((opcode == OP_MOV || opcode == OP_MVN) && rn != 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_DATA_PROCESSING_OPCODE),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }

    uint32_t operand2 = 0;
    bool carry = (cpu->cpsr & DQ_CPSR_C_BIT) != 0u;
    if (immediate) {
        unsigned rotate = (insn >> 8) & 0xFu;
        operand2 = rotate_right(insn & 0xFFu, rotate * 2u);
        if (rotate != 0u) {
            carry = (operand2 & 0x80000000u) != 0u;
        }
    } else if (((insn >> 4) & 1u) == 0u) {
        const unsigned type = (insn >> 5) & 3u;
        const unsigned amount = (insn >> 7) & 0x1Fu;
        const uint32_t rm = (insn & 0xFu) == 15u ? pc + 8u
                                                 : reg(cpu, insn & 0xFu);
        if (!shift_immediate(rm, type, amount, &operand2, &carry)) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_REGISTER_SHIFT),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
    } else {
        const unsigned rs = (insn >> 8) & 0xFu;
        if (((insn >> 7) & 1u) != 0u || rs == 15u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_REGISTER_SHIFT),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        /* A register-specified shift with the PC as destination is
         * UNPREDICTABLE on ARMv5. */
        if (pc_destination) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_REGISTER_SHIFT),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        if (!shift_register(reg(cpu, insn & 0xFu), (insn >> 5) & 3u,
                             reg(cpu, rs) & 0xFFu, &operand2, &carry)) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_REGISTER_SHIFT),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
    }

    /* Reading the PC as an operand gives the instruction address + 8 in
     * ARM state, which the switch jump (`addls pc,pc,r0,lsl #2`) relies
     * on. Only the branch form needs it here, so every other instruction
     * keeps the operand it had and no existing behaviour moves. */
    uint32_t source = reg(cpu, rn);
    /* Reading R15 as an operand is always the instruction address + 8 in ARM
     * state (ARM7 BIOS uses `add r0, pc, #1` then `bx r0` to switch to its
     * Thumb half). */
    if (rn == 15u) {
        source = pc + 8u;
    }
    const uint32_t carry_in = (cpu->cpsr & DQ_CPSR_C_BIT) != 0u ? 1u : 0u;
    uint32_t result = 0;
    switch (opcode) {
    case OP_AND: case OP_TST: result = source & operand2; break;
    case OP_EOR: case OP_TEQ: result = source ^ operand2; break;
    case OP_SUB: case OP_CMP: result = source - operand2; break;
    case OP_RSB: result = operand2 - source; break;
    case OP_ADD: case OP_CMN: result = source + operand2; break;
    case OP_ADC: result = source + operand2 + carry_in; break;
    case OP_SBC: result = source + ~operand2 + carry_in; break;
    case OP_RSC: result = operand2 + ~source + carry_in; break;
    case OP_ORR: result = source | operand2; break;
    case OP_MOV: result = operand2; break;
    case OP_BIC: result = source & ~operand2; break;
    case OP_MVN: result = ~operand2; break;
    default: break;
    }

    if (pc_destination) {
        if (pc_return) {
            /* Exception return: the CPSR comes from the SPSR. */
            return exception_return(it, pc, result & ~3u);
        }
        /* The branch takes its interworking from bit 0: a Thumb target is a
         * state change this interpreter does not execute (refused by name),
         * and bit 0 clear with bit 1 set is an unaligned branch, which is
         * UNPREDICTABLE on ARMv5. A refusal writes nothing. */
        if ((result & 1u) != 0u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_THUMB),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        if ((result & 2u) != 0u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PC),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        cpu->r[15] = result;
        it->executed++;
        return DQ_INTERP_OK;
    }

    /* Arithmetic forms take C and V from the operation and ADC/SBC/RSC also
     * read the incoming C; logical forms take C from the shifter and leave
     * V, as ARMv5 defines them. */
    if (set_flags) {
        switch (opcode) {
        case OP_SUB: case OP_CMP:
            set_sub_flags(cpu, source, operand2, 1u, result);
            break;
        case OP_RSB:
            set_sub_flags(cpu, operand2, source, 1u, result);
            break;
        case OP_SBC:
            set_sub_flags(cpu, source, operand2, carry_in, result);
            break;
        case OP_RSC:
            set_sub_flags(cpu, operand2, source, carry_in, result);
            break;
        case OP_ADD: case OP_CMN:
            set_add_flags(cpu, source, operand2, 0u, result);
            break;
        case OP_ADC:
            set_add_flags(cpu, source, operand2, carry_in, result);
            break;
        default:
            set_nz(cpu, result);
            set_flag(cpu, DQ_CPSR_C_BIT, carry);
            break;
        }
    }
    if (writes) {
        cpu->r[rd] = result;
    }
    cpu->r[15] = pc + 4u;
    it->executed++;
    return DQ_INTERP_OK;
}

/* --- branch --------------------------------------------------------------- */

/* BX and BLX (register): both take the next state from bit 0 of the target
 * (1 = Thumb, 0 = ARM), as ARMv5 defines them; BLX also writes the return
 * address to LR first. A target that is not halfword-aligned in Thumb state,
 * or not word-aligned in ARM state, is UNPREDICTABLE and is refused as
 * `pc` before anything changes; Rm = R15 is refused as `pc` too. The
 * exchange itself does not execute Thumb code: this interpreter still
 * refuses the Thumb state by name (`thumb-mode`), which is what the reset
 * path's target shows. */
static dq_interp_result branch_exchange(dq_interp *it, uint32_t insn,
                                        uint32_t pc, bool link) {
    const unsigned rm = insn & 0xFu;
    if (rm == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    const uint32_t target = reg(it->cpu, rm);
    const bool thumb = (target & 1u) != 0u;
    /* Thumb address = target & ~1, which is always halfword aligned; only an
     * ARM target can be misaligned (ARMv5 BX). The BIOS branches to 0x13B7. */
    if (!thumb && (target & 3u) != 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (link) {
        it->cpu->r[14] = pc + 4u;
    }
    it->cpu->r[15] = thumb ? (target & ~1u) : target;
    if (thumb) {
        it->cpu->cpsr |= DQ_CPSR_T_BIT;
    } else {
        it->cpu->cpsr &= ~DQ_CPSR_T_BIT;
    }
    it->executed++;
    return DQ_INTERP_OK;
}

static dq_interp_result branch(dq_interp *it, uint32_t insn, uint32_t pc) {
    const bool link = ((insn >> 24) & 1u) != 0u;
    int32_t offset = (int32_t)(insn & 0x00FFFFFFu);
    if ((offset & 0x00800000) != 0) {
        offset |= (int32_t)0xFF000000u;
    }
    if (link) {
        it->cpu->r[14] = pc + 4u;
    }
    it->cpu->r[15] = pc + 8u + ((uint32_t)offset << 2);
    it->executed++;
    return DQ_INTERP_OK;
}

/* Addressing-mode shift for a register offset: `amount` is bits 11-7 and
 * `type` bits 6-5, and it never sets the flags. ARMv5 has no RRX in
 * addressing, so ROR #0 rotates by 32 and leaves the value alone. Only
 * encodings whose bit 7 is clear reach here: an odd amount shares its bits
 * 7-4 with the ARMv5TE media multiplies (`smulbb r0,r1,r2` is `0xE1600281`,
 * the same bits 7-4 as `ldr r0,[r1,r2,lsl #1]`), so those forms stay a
 * named refusal instead of being decoded as one or the other. */
static uint32_t shift_offset(uint32_t value, unsigned type, unsigned amount) {
    switch (type) {
    case 0: /* LSL */
        return amount >= 32u ? 0u : value << amount;
    case 1: { /* LSR */
        const unsigned shift = amount == 0u ? 32u : amount;
        return shift >= 32u ? 0u : value >> shift;
    }
    case 2: { /* ASR */
        const unsigned shift = amount == 0u ? 32u : amount;
        if (shift >= 32u) {
            return (value & 0x80000000u) ? 0xFFFFFFFFu : 0u;
        }
        return (uint32_t)((int32_t)value >> shift);
    }
    case 3: { /* ROR; #0 is a rotate by 32, i.e. no change */
        const unsigned rotate = amount & 31u;
        return rotate == 0u ? value
                            : (value >> rotate) | (value << (32u - rotate));
    }
    }
    return value;
}

/* --- load/store ----------------------------------------------------------- */

/* Single word/byte load/store: `cond 010 P U B W L Rn Rd offset12` in the
 * immediate form, and the register-offset form (bit 25 set, bit 4 clear,
 * bit 7 clear) with the offset shifted by an immediate and added or
 * subtracted.
 *
 * Implemented: pre-indexed without writeback (`LDR/STR r,[r,#±off]`),
 * pre-indexed **with writeback** in both flavours (`r,[r,#±off]!` and
 * `r,[r,r]!`; M2's G6, the form `ldrb r5,[r3,#-1]!` at 0x0200099C uses), and
 * **post-indexed** with an immediate offset (`r,[r],#±off`, P=0 with W=0),
 * which always writes the base back after the transfer; the post-indexed form
 * with a register offset also executes. P=0 with W=1 is
 * the unprivileged LDRT/STRT form (forced user-mode access), which this CPU
 * and bus have no privilege model for, so it is refused by name rather than
 * executed with a guessed privilege. A load into the base register wins
 * over the writeback, as ARMv5 specifies, a post-indexed access with the PC
 * as base and a register offset of R15 are UNPREDICTABLE and refused as
 * `pc`, and a bus refusal leaves the base unwritten because no transfer
 * completed. The register offset's odd shift amounts stay the named
 * `load-store-register-offset` refusal (see `shift_offset`). */
static dq_interp_result load_store(dq_interp *it, uint32_t insn, uint32_t pc,
                                   bool register_offset) {
    dq_guest_cpu *cpu = it->cpu;
    const bool pre = ((insn >> 24) & 1u) != 0u;
    const bool up = ((insn >> 23) & 1u) != 0u;
    const bool byte = ((insn >> 22) & 1u) != 0u;
    const bool writeback = ((insn >> 21) & 1u) != 0u;
    const bool load = ((insn >> 20) & 1u) != 0u;
    const unsigned rn = (insn >> 16) & 0xFu;
    const unsigned rd = (insn >> 12) & 0xFu;
    if (!pre && writeback) {
        return refuse(it, pc, dq_interp_unsupported_name(
                            DQ_INTERP_UNSUPPORTED_LOAD_STORE_UNPRIVILEGED),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (rd == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    /* A post-indexed access writes its base back, so a PC base would write
     * the PC (a branch): UNPREDICTABLE, and refused before any access. */
    if (!pre && rn == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    uint32_t offset = 0;
    if (register_offset) {
        const unsigned rm = insn & 0xFu;
        if (rm == 15u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PC),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        offset = shift_offset(reg(cpu, rm), (insn >> 5) & 3u,
                              (insn >> 7) & 0x1Fu);
    } else {
        offset = insn & 0xFFFu;
    }
    /* A writeback is the post-indexed form, or the pre-indexed form with
     * W set. */
    const bool writes_back = !pre || writeback;
    if (writes_back && !load && rd == rn) {
        /* Storing into the base it also writes back is UNPREDICTABLE on
         * ARMv5, for either offset form; a load has a defined answer below
         * (the loaded value). */
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    const uint32_t base = rn == 15u ? pc + 8u : reg(cpu, rn);
    const uint32_t address = pre ? (up ? base + offset : base - offset) : base;

    if (load) {
        if (byte) {
            uint8_t value = 0;
            if (!dq_bus_read8(it->bus, address, &value)) {
                return refuse_bus(it, pc, address, 1u, false);
            }
            cpu->r[rd] = value;
        } else {
            uint32_t value = 0;
            if (!dq_bus_read32(it->bus, address, &value)) {
                return refuse_bus(it, pc, address, 4u, false);
            }
            cpu->r[rd] = value;
        }
    } else if (byte) {
        if (!dq_bus_write8(it->bus, address, (uint8_t)reg(cpu, rd))) {
            return refuse_bus(it, pc, address, 1u, true);
        }
    } else {
        if (!dq_bus_write32(it->bus, address, reg(cpu, rd))) {
            return refuse_bus(it, pc, address, 4u, true);
        }
    }
    /* Post-indexed writes the base back only after a successful transfer,
     * and a load into the base itself keeps the loaded value. */
    if (writes_back && !(load && rd == rn)) {
        cpu->r[rn] = up ? base + offset : base - offset;
    }
    cpu->r[15] = pc + 4u;
    it->executed++;
    return DQ_INTERP_OK;
}

/* --- extra load/store ----------------------------------------------------- */

/* ARMv5TE's dual transfers share bits 7-4 with LDRSB/LDRSH: 1101 loads a
 * pair and 1111 stores one, and L (bit 20) clear is the only thing that
 * tells them from the signed halfword forms. They are decoded here by that
 * bit, because the halfword path below would have read an LDRD as a byte
 * store (op 10 with L clear). The offset is imm4H:imm4L, the base is
 * written back after both transfers, and an unaligned address, an odd
 * first register, a writeback into the transferred pair and the P=0/W=1
 * form are UNPREDICTABLE on ARMv5, so each is a named refusal rather
 * than a guess. A pair whose second register would be R15 and a PC base
 * with a writeback are `pc` refusals. There is no register-offset dual
 * form on ARMv5, so I=0 keeps its named refusal. */
static dq_interp_result dual_load_store(dq_interp *it, uint32_t insn,
                                        uint32_t pc) {
    dq_guest_cpu *cpu = it->cpu;
    const bool pre = ((insn >> 24) & 1u) != 0u;
    const bool up = ((insn >> 23) & 1u) != 0u;
    const bool immediate = ((insn >> 22) & 1u) != 0u;
    const bool writeback = ((insn >> 21) & 1u) != 0u;
    const unsigned rn = (insn >> 16) & 0xFu;
    const unsigned rd = (insn >> 12) & 0xFu;
    const uint32_t offset = ((insn >> 4) & 0xF0u) | (insn & 0xFu);
    /* 1101 is LDRD and 1111 is STRD: bit 5 is the store bit. */
    const bool load = ((insn >> 5) & 1u) == 0u;
    const bool writes_back = !pre || writeback;

    if (!immediate) {
        /* There is no register-offset dual form on ARMv5. */
        return refuse(it, pc, dq_interp_unsupported_name(
                      DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE_REGISTER_OFFSET),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (rd == 15u || rd == 14u) {
        /* Rd+1 is written too, so R14 would write the PC. */
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if ((rd & 1u) != 0u || (!pre && writeback)) {
        /* An odd pair and P=0 with W=1 have no defined dual form. */
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (rn == 15u && writes_back) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (writes_back && (rn == rd || rn == rd + 1u)) {
        /* The writeback would land in a register the transfer writes. */
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    const uint32_t base = rn == 15u ? pc + 8u : reg(cpu, rn);
    const uint32_t address = pre ? (up ? base + offset : base - offset) : base;
    if ((address & 3u) != 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_UNALIGNED),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (load) {
        uint32_t low = 0;
        uint32_t high = 0;
        if (!dq_bus_read32(it->bus, address, &low)) {
            return refuse_bus(it, pc, address, 4u, false);
        }
        if (!dq_bus_read32(it->bus, address + 4u, &high)) {
            /* The first word already landed: the second register and the
             * base stay unchanged, which the header names. */
            cpu->r[rd] = low;
            return refuse_bus(it, pc, address + 4u, 4u, false);
        }
        cpu->r[rd] = low;
        cpu->r[rd + 1u] = high;
    } else {
        if (!dq_bus_write32(it->bus, address, reg(cpu, rd))) {
            return refuse_bus(it, pc, address, 4u, true);
        }
        if (!dq_bus_write32(it->bus, address + 4u, reg(cpu, rd + 1u))) {
            /* The first word was stored and the base stays unwritten. */
            return refuse_bus(it, pc, address + 4u, 4u, true);
        }
    }
    if (pre) {
        if (writeback) {
            cpu->r[rn] = address;
        }
    } else {
        cpu->r[rn] = up ? base + offset : base - offset;
    }
    cpu->r[15] = pc + 4u;
    it->executed++;
    return DQ_INTERP_OK;
}

/* Decodes and executes the immediate-offset extra load/store forms. `op` is
 * bits 6-5: 01 LDRH/STRH, 10 LDRSB, 11 LDRSH; 00 is every other form in
 * this space (the unallocated encodings around the dual transfers among
 * them) and is refused by name rather than decoded as one. A halfword
 * access to an odd address is
 * UNPREDICTABLE on ARMv5, so it is refused as `unaligned` instead of a
 * guessed rotate; a byte access is always aligned. */
static dq_interp_result extra_load_store(dq_interp *it, uint32_t insn,
                                        uint32_t pc) {
    dq_guest_cpu *cpu = it->cpu;
    const bool pre = ((insn >> 24) & 1u) != 0u;
    const bool up = ((insn >> 23) & 1u) != 0u;
    const bool immediate = ((insn >> 22) & 1u) != 0u;
    const bool writeback = ((insn >> 21) & 1u) != 0u;
    const bool load = ((insn >> 20) & 1u) != 0u;
    const unsigned rn = (insn >> 16) & 0xFu;
    const unsigned rd = (insn >> 12) & 0xFu;
    const unsigned op = (insn >> 5) & 3u;
    const bool byte = op == 2u;
    /* A writeback is the post-indexed form, or the pre-indexed form with
     * W set. */
    const bool writes_back = !pre || writeback;

    /* Dual transfers: bits 7-4 is 1101 (LDRD) or 1111 (STRD) and L (bit
     * 20) is clear. The signed halfword forms share those bits with L set,
     * so testing L here avoids the byte-store misdecode the halfword path
     * below would have made. */
    const unsigned form = (insn >> 4) & 0xFu;
    if (!load && (form == 0xDu || form == 0xFu)) {
        return dual_load_store(it, insn, pc);
    }
    if (op == 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    /* P=0 with W=1 is the unprivileged LDRHT/STRHT form (a forced
     * user-mode access); this CPU and bus have no privilege model for it,
     * so it is refused by name. P=0 with W=0 is the post-indexed form,
     * which executes below. */
    if (!pre && writeback) {
        return refuse(it, pc, dq_interp_unsupported_name(
                            DQ_INTERP_UNSUPPORTED_LOAD_STORE_UNPRIVILEGED),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (rd == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }

    /* Offset: an immediate (I=1) or a register's value (I=0). A register
     * offset of R15 is UNPREDICTABLE, and so is writing the base back
     * while the offset register is the base itself or while the transfer
     * writes the base register; each is a named refusal, never a guess. */
    uint32_t offset;
    if (immediate) {
        offset = ((insn >> 4) & 0xF0u) | (insn & 0xFu);
    } else {
        const unsigned rm = insn & 0xFu;
        if (rm == 15u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PC),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        /* The writeback consumes the offset register's value, so using the
         * base itself as that register is UNPREDICTABLE on ARMv5, and the
         * class names the form it happened in: pre-indexed keeps the
         * register-offset name, post-indexed its own. */
        if (writes_back && rm == rn) {
            return refuse(it, pc, dq_interp_unsupported_name(
                      pre ? DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE_REGISTER_OFFSET
                          : DQ_INTERP_UNSUPPORTED_LOAD_STORE_POST_INDEX),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        offset = reg(cpu, rm);
    }
    if (writes_back && !load && rd == rn) {
        /* A store whose data register is the base it also writes back is
         * UNPREDICTABLE on ARMv5; a load has the defined answer below
         * (the loaded value wins over the writeback). */
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_LOAD_STORE_WRITEBACK),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (!pre && rn == 15u) {
        /* A post-indexed access writes the base back, so a PC base would
         * write the PC (a branch): UNPREDICTABLE, refused before any
         * access. */
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    const uint32_t base = rn == 15u ? pc + 8u : reg(cpu, rn);
    /* Pre-indexed uses the offset address; the post-indexed form transfers
     * at the base and writes `base ± offset` back afterwards. */
    const uint32_t address = pre ? (up ? base + offset : base - offset) : base;
    if (!byte && (address & 1u) != 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_UNALIGNED),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }

    if (load) {
        if (byte) {
            uint8_t value = 0;
            if (!dq_bus_read8(it->bus, address, &value)) {
                return refuse_bus(it, pc, address, 1u, false);
            }
            cpu->r[rd] = (uint32_t)(int32_t)(int8_t)value;
        } else {
            uint16_t value = 0;
            if (!dq_bus_read16(it->bus, address, &value)) {
                return refuse_bus(it, pc, address, 2u, false);
            }
            cpu->r[rd] = op == 3u ? (uint32_t)(int32_t)(int16_t)value
                                  : (uint32_t)value;
        }
    } else if (!dq_bus_write16(it->bus, address,
                               (uint16_t)(reg(cpu, rd) & 0xFFFFu))) {
        return refuse_bus(it, pc, address, 2u, true);
    }
    /* The base is written back only after a successful transfer, so a
     * refused transfer leaves it unwritten: pre-indexed stores the offset
     * address, post-indexed stores `base ± offset`, and a load into the
     * base keeps the loaded value. */
    if (pre) {
        if (writeback) {
            cpu->r[rn] = address;
        }
    } else if (!(load && rd == rn)) {
        cpu->r[rn] = up ? base + offset : base - offset;
    }

    cpu->r[15] = pc + 4u;
    it->executed++;
    return DQ_INTERP_OK;
}

/* --- multiply ------------------------------------------------------------- */

/* Short form: `cond 000000 A S Rd Rn Rs 1001 Rm`; long form:
 * `cond 00001 U A S RdHi RdLo Rs 1001 Rm`. A register operand of R15, a
 * short-form destination of R15 and a long half of R15 are UNPREDICTABLE
 * (`pc`); a long form whose halves are one register is UNPREDICTABLE
 * (`multiply`). S sets N and Z only: C and V are meaningless for a
 * multiply on ARMv5, so they keep their previous values. */
static dq_interp_result multiply(dq_interp *it, uint32_t insn, uint32_t pc) {
    dq_guest_cpu *cpu = it->cpu;
    const bool long_form = (insn & 0x0F8000F0u) == 0x00800090u;
    const bool accumulate = ((insn >> 21) & 1u) != 0u;
    const bool set_flags = ((insn >> 20) & 1u) != 0u;
    const unsigned rs = (insn >> 8) & 0xFu;
    const unsigned rm = insn & 0xFu;

    if (long_form) {
        const bool signed_form = ((insn >> 22) & 1u) != 0u;
        const unsigned rd_hi = (insn >> 16) & 0xFu;
        const unsigned rd_lo = (insn >> 12) & 0xFu;
        if (rd_hi == rd_lo) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_MULTIPLY),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        if (rd_hi == 15u || rd_lo == 15u || rs == 15u || rm == 15u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PC),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        const uint32_t rs_value = reg(cpu, rs);
        const uint32_t rm_value = reg(cpu, rm);
        uint64_t result = 0;
        if (signed_form) {
            int64_t wide = (int64_t)(int32_t)rm_value *
                           (int64_t)(int32_t)rs_value;
            if (accumulate) {
                const uint64_t pair = ((uint64_t)reg(cpu, rd_hi) << 32) |
                                      (uint64_t)reg(cpu, rd_lo);
                wide += (int64_t)pair;
            }
            result = (uint64_t)wide;
        } else {
            result = (uint64_t)rm_value * (uint64_t)rs_value;
            if (accumulate) {
                result += ((uint64_t)reg(cpu, rd_hi) << 32) |
                           (uint64_t)reg(cpu, rd_lo);
            }
        }
        cpu->r[rd_lo] = (uint32_t)result;
        cpu->r[rd_hi] = (uint32_t)(result >> 32);
        if (set_flags) {
            set_flag(cpu, DQ_CPSR_N_BIT,
                     (result & 0x8000000000000000ull) != 0u);
            set_flag(cpu, DQ_CPSR_Z_BIT, result == 0u);
        }
    } else {
        const unsigned rd = (insn >> 16) & 0xFu;
        const unsigned rn = (insn >> 12) & 0xFu;
        if (rd == 15u || rs == 15u || rm == 15u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PC),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        uint32_t result = reg(cpu, rm) * reg(cpu, rs);
        if (accumulate) {
            result += reg(cpu, rn);
        }
        cpu->r[rd] = result;
        if (set_flags) {
            set_nz(cpu, result);
        }
    }
    cpu->r[15] = pc + 4u;
    it->executed++;
    return DQ_INTERP_OK;
}

/* --- PSR transfer --------------------------------------------------------- */

/* MRS: `cond 00010 R 00 1111 Rd 0000 0000 0000`; MSR register:
 * `cond 00010 R 10 mask 1111 0000 0000 Rm`; MSR immediate:
 * `cond 00110 R 10 mask 1111 rotate imm8`. A mode change goes through the
 * `dq_guest_cpu` bank container (CTR-042), never through a second copy of
 * the state. Rd/Rm = R15 is refused as `pc`; an SPSR access in User or
 * System is `psr` (no SPSR bank exists); MSR with field mask 0 is `psr`; an
 * MSR whose mode bits would be illegal is `psr` and changes nothing. In
 * User mode only the condition flags are writable. */
static dq_interp_result psr_transfer(dq_interp *it, uint32_t insn,
                                     uint32_t pc) {
    dq_guest_cpu *cpu = it->cpu;
    const bool spsr = ((insn >> 22) & 1u) != 0u;
    const dq_cpu_mode mode = dq_cpu_get_mode(cpu);

    if ((insn & 0x0FBF0FFFu) == 0x010F0000u) {
        const unsigned rd = (insn >> 12) & 0xFu;
        if (rd == 15u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PC),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        uint32_t value = 0;
        const bool ok = spsr ? dq_cpu_get_spsr(cpu, mode, &value)
                             : dq_cpu_get_cpsr(cpu, &value);
        if (!ok) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PSR),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        cpu->r[rd] = value;
    } else {
        const unsigned field_mask = (insn >> 16) & 0xFu;
        if (field_mask == 0u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PSR),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        uint32_t value = 0;
        if (((insn >> 25) & 1u) != 0u) {
            const unsigned rotate = (insn >> 8) & 0xFu;
            value = rotate_right(insn & 0xFFu, rotate * 2u);
        } else {
            const unsigned rm = insn & 0xFu;
            if (rm == 15u) {
                return refuse(it, pc, dq_interp_unsupported_name(
                                          DQ_INTERP_UNSUPPORTED_PC),
                              DQ_INTERP_FAULT_UNIMPLEMENTED);
            }
            value = reg(cpu, rm);
        }
        uint32_t mask = 0;
        for (unsigned i = 0; i < 4u; i++) {
            if (((field_mask >> i) & 1u) != 0u) {
                mask |= 0xFFu << (8u * i);
            }
        }
        if (mode == DQ_CPU_MODE_USER) {
            mask &= 0xF0000000u;
        }
        const uint32_t merged = value & mask;
        if (spsr) {
            uint32_t current = 0;
            if (!dq_cpu_get_spsr(cpu, mode, &current) ||
                !dq_cpu_set_spsr(cpu, mode, (current & ~mask) | merged)) {
                return refuse(it, pc, dq_interp_unsupported_name(
                                          DQ_INTERP_UNSUPPORTED_PSR),
                              DQ_INTERP_FAULT_UNIMPLEMENTED);
            }
        } else if (!dq_cpu_set_cpsr(cpu, (cpu->cpsr & ~mask) | merged)) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PSR),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
    }
    cpu->r[15] = pc + 4u;
    it->executed++;
    return DQ_INTERP_OK;
}

/* --- block transfer ------------------------------------------------------- */

/* `cond 100 P U S W L Rn list`, lowest-numbered register at the lowest
 * address. Refusals: an empty list is `block-transfer`; Rn = R15 or the PC
 * in the list is `pc`; the `^` user-register bit is `block-transfer` (no
 * user-bank transfer is modelled); writeback to a base the transfer also
 * covers is `block-transfer` (UNPREDICTABLE). A mid-transfer bus refusal
 * names the failing access and keeps the transfers already made: a block
 * transfer is not atomic, and no later transfer is guessed. */
static dq_interp_result block_transfer(dq_interp *it, uint32_t insn,
                                       uint32_t pc) {
    dq_guest_cpu *cpu = it->cpu;
    const bool pre = ((insn >> 24) & 1u) != 0u;
    const bool up = ((insn >> 23) & 1u) != 0u;
    const bool user_bank = ((insn >> 22) & 1u) != 0u;
    const bool writeback = ((insn >> 21) & 1u) != 0u;
    const bool load = ((insn >> 20) & 1u) != 0u;
    const unsigned rn = (insn >> 16) & 0xFu;
    const uint32_t list = insn & 0xFFFFu;

    if (list == 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_BLOCK_TRANSFER),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (rn == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    /* An LDM whose list holds the PC is the game's function return: the PC
     * is loaded last and the base is written back before the branch. An STM
     * that writes the PC and an LDM that loads it with S set (a CPSR
     * restore) stay outside the subset, by name. */
    if ((list & 0x8000u) != 0u && !load) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    /* A user-bank transfer (`^`) is only in the subset for the exception
     * return, `ldm ..., {pc}^`; every other user-bank form stays refused. */
    if ((user_bank && !(load && (list & 0x8000u) != 0u)) ||
        (writeback && ((list >> rn) & 1u) != 0u)) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_BLOCK_TRANSFER),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }

    unsigned count = 0;
    for (unsigned i = 0; i < 16u; i++) {
        count += (list >> i) & 1u;
    }
    uint32_t address = reg(cpu, rn);
    if (pre && up) {
        address += 4u; /* IB */
    } else if (!pre && !up) {
        address -= 4u * (count - 1u); /* DA */
    } else if (pre && !up) {
        address -= 4u * count; /* DB */
    }

    uint32_t next = address;
    uint32_t loaded_pc = 0;
    bool pc_loaded = false;
    for (unsigned i = 0; i < 16u; i++) {
        if (((list >> i) & 1u) == 0u) {
            continue;
        }
        if (load) {
            uint32_t value = 0;
            if (!dq_bus_read32(it->bus, next, &value)) {
                return refuse_bus(it, pc, next, 4u, false);
            }
            if (i == 15u) {
                /* Loaded last, after the other registers. An odd value
                 * would switch state, which an LDM cannot do on ARMv5, so
                 * it is UNPREDICTABLE and refused: the base is not
                 * written back and the PC does not move (the registers
                 * loaded before it are kept, as a mid-transfer bus
                 * refusal already keeps the transfers made). */
                if ((value & 1u) != 0u) {
                    return refuse(it, pc, dq_interp_unsupported_name(
                                              DQ_INTERP_UNSUPPORTED_PC),
                                  DQ_INTERP_FAULT_UNIMPLEMENTED);
                }
                loaded_pc = value;
                pc_loaded = true;
            } else {
                cpu->r[i] = value;
            }
        } else if (!dq_bus_write32(it->bus, next, reg(cpu, i))) {
            return refuse_bus(it, pc, next, 4u, true);
        }
        next += 4u;
    }
    if (writeback) {
        cpu->r[rn] = up ? reg(cpu, rn) + 4u * count
                        : reg(cpu, rn) - 4u * count;
    }
    if (pc_loaded) {
        if (user_bank) {
            /* `ldm ..., {pc}^` is the exception return: the CPSR comes from
             * the SPSR of the mode being left. */
            return exception_return(it, pc, loaded_pc);
        }
        /* The function return: the writeback is already done and the PC is
         * the last value the transfer loaded, so it becomes the next PC
         * instead of `pc + 4`. It is an even (ARM-state) address, checked
         * above. */
        cpu->r[15] = loaded_pc;
        it->executed++;
        return DQ_INTERP_OK;
    }
    cpu->r[15] = pc + 4u;
    it->executed++;
    return DQ_INTERP_OK;
}

/* --- coprocessor ---------------------------------------------------------- */

/* MRC/MCR are the only coprocessor forms routed (`cond 1110`, bit 4 = 1).
 * CDP, LDC/STC and every other coprocessor form keep the `coprocessor`
 * refusal. With no registered CP15 resolver the refusal is exactly the old
 * one: same result, `detail`, `fault_pc`, and untouched CPU and memory. With
 * one, the resolver's value reaches Rd (MRC) or receives Rd's value (MCR);
 * Rd = 15 is refused because a coprocessor transfer to the PC is
 * UNPREDICTABLE. */
static dq_interp_result coprocessor(dq_interp *it, uint32_t insn,
                                   uint32_t pc) {
    if ((insn & 0x0F000010u) != 0x0E000010u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_COPROCESSOR),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    const unsigned rd = (insn >> 12) & 0xFu;
    if (rd == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_COPROCESSOR),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    dq_cp15_access access;
    access.kind = ((insn >> 20) & 1u) != 0u ? DQ_CP15_READ : DQ_CP15_WRITE;
    access.cp = (insn >> 8) & 0xFu;
    access.op1 = (insn >> 21) & 7u;
    access.crn = (insn >> 16) & 0xFu;
    access.crm = insn & 0xFu;
    access.op2 = (insn >> 5) & 7u;
    access.reg = rd;
    const char *detail = NULL;
    uint32_t value = reg(it->cpu, rd);
    const dq_cp15_result result =
        access.kind == DQ_CP15_READ
            ? dq_cp15_read(&access, &value, &detail)
            : dq_cp15_write(&access, value, &detail);
    if (result != DQ_CP15_OK) {
        return refuse(it, pc,
                      detail != NULL
                          ? detail
                          : dq_interp_unsupported_name(
                                DQ_INTERP_UNSUPPORTED_COPROCESSOR),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (access.kind == DQ_CP15_READ) {
        it->cpu->r[rd] = value;
    }
    it->cpu->r[15] = pc + 4u;
    it->executed++;
    return DQ_INTERP_OK;
}

/* --- exception return ----------------------------------------------------- */

/* `movs pc, lr`, `subs pc, lr, #4`, `ldm ..., {pc}^` and their S-bit forms
 * restore the CPSR from the SPSR of the current mode (CTR-286). A return from
 * User or System has no SPSR bank, so it stays a named `psr` refusal. */
static dq_interp_result exception_return(dq_interp *it, uint32_t pc,
                                         uint32_t target) {
    if (getenv("DQ_EXC_DEBUG") != NULL) {
        /* uint32_t is `unsigned long` on arm-none-eabi; cast for %X (CTR-373). */
        fprintf(stderr, "exc pc=%08X target=%08X cpsr=%08X\n", (unsigned)pc,
                (unsigned)target, (unsigned)it->cpu->cpsr);
    }
    dq_guest_cpu *cpu = it->cpu;
    const unsigned mode = cpu->cpsr & DQ_CPSR_MODE_MASK;
    if (mode == (unsigned)DQ_CPU_MODE_USER ||
        mode == (unsigned)DQ_CPU_MODE_SYSTEM) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PSR),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    uint32_t spsr = 0u;
    if (!dq_cpu_get_spsr(cpu, (dq_cpu_mode)mode, &spsr)) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PSR),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    const unsigned next_mode = spsr & DQ_CPSR_MODE_MASK;
    if (!dq_cpu_set_mode(cpu, (dq_cpu_mode)next_mode)) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PSR),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    cpu->cpsr = spsr;
    cpu->r[15] = target;
    it->executed++;
    return DQ_INTERP_OK;
}

/* --- step ----------------------------------------------------------------- */

dq_interp_result dq_interp_step(dq_interp *it) {
    if (it == NULL || it->cpu == NULL || it->bus == NULL) {
        return DQ_INTERP_FAULT_UNIMPLEMENTED;
    }
    dq_guest_cpu *cpu = it->cpu;
    it->fault_pc = 0;
    it->detail = NULL;
    it->fault_addr = 0u;
    it->fault_width = 0u;
    it->fault_write = false;
    const uint32_t pc = cpu->r[15];
    if ((cpu->cpsr & DQ_CPSR_T_BIT) != 0u) {
        return dq_thumb_step(it);
    }
    if ((pc & 3u) != 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    uint32_t insn = 0;
    if (!dq_bus_read32(it->bus, pc, &insn)) {
        return refuse_bus(it, pc, pc, 4u, false);
    }

    const unsigned cond = insn >> 28;
    if (cond == 0xFu) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_UNDEFINED),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (cond != 0xEu && !dq_cpu_condition_passed(cpu, cond)) {
        cpu->r[15] = pc + 4u;
        it->executed++;
        return DQ_INTERP_OK;
    }

    /* SWI (bits 27-24 = 1111, cond already known not to be 1111) is a BIOS
     * service call, not coprocessor traffic: the runtime dispatches services
     * before the interpreter, so reaching one here is a named `swi` refusal
     * instead of being logged as CP15 (M2's G4). */
    if ((insn & 0x0F000000u) == 0x0F000000u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_SWI),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }

    /* BX is in the 000 space and the register-offset load/store form is in
     * the 011 space, so both are resolved before the space switch (the ARM
     * encoding table overloads those bit patterns with the media forms).
     * BLX (register) is `cond 0001 0010 1111 1111 1111 0011 Rm`, so it
     * differs from BX in bits 7-4 and must be resolved before the MSR
     * pattern, which shares bits 27-20 with it. */
    if ((insn & 0x0FFFFFF0u) == 0x012FFF10u) {
        return branch_exchange(it, insn, pc, false);
    }
    if ((insn & 0x0FFFFFF0u) == 0x012FFF30u) {
        return branch_exchange(it, insn, pc, true);
    }
    /* CLZ (ARMv5TE) shares bits 27-25 with the media space, so it is decoded
     * before the space switch. `cond 0001 0110 1111 Rd 1111 0001 Rm`; the
     * DS dispatcher at 0x01FF8038 is `clz r0, r1` (0xE16F0F11). R15 as
     * either register is UNPREDICTABLE and stays a `pc` refusal. */
    if ((insn & 0x0FFF0FF0u) == 0x016F0F10u) {
        const unsigned rd = (insn >> 12) & 0xFu;
        const unsigned rm = insn & 0xFu;
        if (rd == 0xFu || rm == 0xFu) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PC),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        uint32_t value = cpu->r[rm];
        uint32_t zeros = 0u;
        if (value == 0u) {
            zeros = 32u;
        } else {
            while ((value & 0x80000000u) == 0u) {
                value <<= 1;
                ++zeros;
            }
        }
        cpu->r[rd] = zeros;
        cpu->r[15] = pc + 4u;
        it->executed++;
        return DQ_INTERP_OK;
    }
    if ((insn & 0x0C000000u) == 0x04000000u &&
        ((insn >> 25) & 1u) != 0u && ((insn >> 4) & 1u) == 0u) {
        if (((insn >> 7) & 1u) != 0u) {
            /* An odd shift amount shares its bits 7-4 with the ARMv5TE
             * media multiplies, so it is refused rather than guessed. */
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_LOAD_STORE_REGISTER_OFFSET),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        return load_store(it, insn, pc, true);
    }

    /* MRS leaves bits 11-0 at 0 and bits 19-16 at 1111; MSR register leaves
     * bits 15-12 at 1111 and bits 11-4 at 0. The pattern is that precise
     * so it cannot swallow another form that shares bits 27-20 (BLX). */
    if ((insn & 0x0FBF0FFFu) == 0x010F0000u ||
        (insn & 0x0FB0FFF0u) == 0x0120F000u ||
        (insn & 0x0FB00000u) == 0x03200000u) {
        return psr_transfer(it, insn, pc);
    }

    const unsigned space = (insn >> 25) & 7u;
    switch (space) {
    case 0: { /* 000: multiply, extra load/store, data-processing register,
               *      PSR transfer, swap */
        if (((insn >> 4) & 1u) != 0u) {
            if ((insn & 0x0F8000F0u) == 0x00800090u ||
                (insn & 0x0FC000F0u) == 0x00000090u) {
                return multiply(it, insn, pc);
            }
            if ((insn & 0x0FB00FF0u) == 0x01000090u) {
                return refuse(it, pc, dq_interp_unsupported_name(
                                          DQ_INTERP_UNSUPPORTED_SWAP),
                              DQ_INTERP_FAULT_UNIMPLEMENTED);
            }
            /* Halfword/signed/dual transfers use bits 7-4 = 1xx1;
             * multiply and swap above have bits 6-5 = 00. The three
             * implemented forms execute; anything else in that space is a
             * named refusal from extra_load_store(). */
            if ((insn & 0x00000090u) == 0x00000090u) {
                return extra_load_store(it, insn, pc);
            }
        }
        return data_processing(it, insn, pc);
    }
    case 1: /* 001: data-processing immediate */
        return data_processing(it, insn, pc);
    case 2: /* 010: single word/byte load/store */
        return load_store(it, insn, pc, false);
    case 3: /* 011: media or undefined */
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_MEDIA),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    case 4: /* 100: block transfer */
        return block_transfer(it, insn, pc);
    case 5: /* 101: branch */
        return branch(it, insn, pc);
    case 6: /* 110 */
    case 7: /* 111 */
    default:
        return coprocessor(it, insn, pc);
    }
}

/* Delivery at an instruction boundary (M3-002). The handler word is read the
 * way the hardware reads it; a bus refusal or a zero word leaves the entry
 * refused, so nothing is invented. An entered exception is not an executed
 * instruction and does not consume budget. */
static bool deliver_at_boundary(dq_interp *it) {
    if (it->irq == NULL) {
        return false;
    }
    uint32_t handler = 0u;
    if (!dq_bus_read32(it->bus, DQ_GUEST_IRQ_HANDLER_PTR, &handler)) {
        handler = 0u;
    }
    if (dq_guest_irq_enter(it->irq, it->cpu, it->cpu->r[15], handler) !=
        DQ_GUEST_IRQ_ENTERED) {
        return false;
    }
    it->irq_entries++;
    return true;
}

dq_interp_result dq_interp_run(dq_interp *it, uint32_t budget) {
    if (it == NULL || it->cpu == NULL) {
        return DQ_INTERP_FAULT_UNIMPLEMENTED;
    }
    it->run_executed = 0u;
    uint32_t steps = 0u;
    while (steps < budget) {
        if (it->cpu->r[15] == it->stop_pc) {
            return DQ_INTERP_STOP;
        }
        if (deliver_at_boundary(it)) {
            continue; /* the handler executes on the next iteration */
        }
        const dq_interp_result result = dq_interp_step(it);
        if (result != DQ_INTERP_OK) {
            return result;
        }
        it->run_executed++;
        steps++;
    }
    return DQ_INTERP_BUDGET;
}
