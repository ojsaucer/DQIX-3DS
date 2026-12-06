#include "dqix3ds/guest_interp.h"

#include <string.h>

#include "dqix3ds/cp15.h"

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

static bool cpu_ready(const dq_guest_cpu *cpu) {
    const unsigned mode = cpu->cpsr & DQ_CPSR_MODE_MASK;
    return mode != 0u;
}

bool dq_interp_default_enabled(void) { return false; }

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
    case DQ_INTERP_UNSUPPORTED_THUMB: return "thumb";
    case DQ_INTERP_UNSUPPORTED_MEDIA: return "media";
    case DQ_INTERP_UNSUPPORTED_REGISTER_SHIFT: return "register-shift";
    case DQ_INTERP_UNSUPPORTED_LOAD_STORE_REGISTER_OFFSET:
        return "load-store-register-offset";
    case DQ_INTERP_UNSUPPORTED_LOAD_STORE_POST_INDEX:
        return "load-store-post-index";
    case DQ_INTERP_UNSUPPORTED_LOAD_STORE_WRITEBACK:
        return "load-store-writeback";
    case DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE: return "extra-load-store";
    case DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE_REGISTER_OFFSET:
        return "extra-load-store-register-offset";
    case DQ_INTERP_UNSUPPORTED_UNALIGNED: return "unaligned";
    case DQ_INTERP_UNSUPPORTED_DATA_PROCESSING_OPCODE:
        return "data-processing-opcode";
    case DQ_INTERP_UNSUPPORTED_PC: return "pc";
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
 * is bits 11-7. For LSR/ASR #0 and ROR #0 the ARM encodes shifts by 32 and
 * RRX; RRX is not implemented here and is refused. */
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
    case 3: /* ROR; #0 is RRX (carry through), refused rather than guessed */
        if (shift == 0) {
            return false;
        }
        *carry = ((value >> (shift - 1u)) & 1u) != 0u;
        *out = (value >> shift) | (value << (32u - shift));
        return true;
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

static void set_arithmetic_flags(dq_guest_cpu *cpu, uint32_t a, uint32_t b,
                                 uint32_t result, bool subtract) {
    const uint32_t operands = subtract ? ~b : b;
    const uint32_t carry_in = subtract ? 1u : 0u;
    const uint64_t wide = (uint64_t)a + (uint64_t)operands + carry_in;
    const bool carry = (wide >> 32) != 0u;
    const uint32_t overflow = (a ^ result) & (operands ^ result);
    set_nz(cpu, result);
    set_flag(cpu, DQ_CPSR_C_BIT, carry);
    set_flag(cpu, DQ_CPSR_V_BIT, (overflow & 0x80000000u) != 0u);
}

/* --- data processing ------------------------------------------------------ */

typedef enum {
    OP_AND = 0, OP_EOR = 1, OP_SUB = 2, OP_ADD = 4,
    OP_ORR = 12, OP_MOV = 13, OP_CMP = 10, OP_TST = 8
} dp_opcode;

static bool dp_supported(unsigned opcode) {
    return opcode == OP_AND || opcode == OP_EOR || opcode == OP_SUB ||
           opcode == OP_ADD || opcode == OP_ORR || opcode == OP_MOV ||
           opcode == OP_CMP || opcode == OP_TST;
}

static dq_interp_result data_processing(dq_interp *it, uint32_t insn,
                                        uint32_t pc) {
    dq_guest_cpu *cpu = it->cpu;
    const unsigned opcode = (insn >> 21) & 0xFu;
    const bool set_flags = ((insn >> 20) & 1u) != 0u;
    const unsigned rn = (insn >> 16) & 0xFu;
    const unsigned rd = (insn >> 12) & 0xFu;
    const bool immediate = ((insn >> 25) & 1u) != 0u;

    if (!dp_supported(opcode)) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_DATA_PROCESSING_OPCODE),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    /* Only CMP/TST are allowed to write no register; every other opcode
     * needs a real destination. PC destinations are branches, not
     * data-processing. */
    const bool writes = opcode != OP_CMP && opcode != OP_TST;
    if (writes && rd == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (!writes && !set_flags) {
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
    } else {
        if (((insn >> 4) & 1u) != 0u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_REGISTER_SHIFT),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        const unsigned type = (insn >> 5) & 3u;
        const unsigned amount = (insn >> 7) & 0x1Fu;
        if (!shift_immediate(reg(cpu, insn & 0xFu), type, amount, &operand2,
                             &carry)) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_REGISTER_SHIFT),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
    }

    const uint32_t source = reg(cpu, rn);
    uint32_t result = 0;
    switch (opcode) {
    case OP_AND: result = source & operand2; break;
    case OP_TST: result = source & operand2; break;
    case OP_EOR: result = source ^ operand2; break;
    case OP_SUB: result = source - operand2; break;
    case OP_CMP: result = source - operand2; break;
    case OP_ADD: result = source + operand2; break;
    case OP_ORR: result = source | operand2; break;
    case OP_MOV: result = operand2; break;
    default: break;
    }

    if (set_flags) {
        if (opcode == OP_SUB || opcode == OP_CMP) {
            set_arithmetic_flags(cpu, source, operand2, result, true);
        } else if (opcode == OP_ADD) {
            set_arithmetic_flags(cpu, source, operand2, result, false);
        } else {
            set_nz(cpu, result);
            set_flag(cpu, DQ_CPSR_C_BIT, carry);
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

static dq_interp_result branch_bx(dq_interp *it, uint32_t insn, uint32_t pc) {
    const unsigned rm = insn & 0xFu;
    if (rm == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    const uint32_t target = reg(it->cpu, rm);
    if ((target & 1u) != 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_THUMB),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    it->cpu->r[15] = target;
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

/* --- load/store ----------------------------------------------------------- */

static dq_interp_result load_store(dq_interp *it, uint32_t insn, uint32_t pc) {
    dq_guest_cpu *cpu = it->cpu;
    const bool pre = ((insn >> 24) & 1u) != 0u;
    const bool up = ((insn >> 23) & 1u) != 0u;
    const bool byte = ((insn >> 22) & 1u) != 0u;
    const bool writeback = ((insn >> 21) & 1u) != 0u;
    const bool load = ((insn >> 20) & 1u) != 0u;
    const unsigned rn = (insn >> 16) & 0xFu;
    const unsigned rd = (insn >> 12) & 0xFu;
    if (!pre) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_LOAD_STORE_POST_INDEX),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (writeback) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_LOAD_STORE_WRITEBACK),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (rd == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    const uint32_t offset = insn & 0xFFFu;
    const uint32_t base = rn == 15u ? pc + 8u : reg(cpu, rn);
    const uint32_t address = up ? base + offset : base - offset;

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
    cpu->r[15] = pc + 4u;
    it->executed++;
    return DQ_INTERP_OK;
}

/* --- extra load/store ----------------------------------------------------- */

/* Decodes and executes the immediate-offset extra load/store forms. `op` is
 * bits 6-5: 01 LDRH/STRH, 10 LDRSB, 11 LDRSH; 00 is every other form in
 * this space (the ARMv5TE dual transfers among them) and is refused by
 * name rather than decoded as one. A halfword access to an odd address is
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

    if (op == 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (!immediate) {
        return refuse(it, pc, dq_interp_unsupported_name(
                    DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE_REGISTER_OFFSET),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (!pre) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_LOAD_STORE_POST_INDEX),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (writeback) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_LOAD_STORE_WRITEBACK),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    if (rd == 15u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }

    const uint32_t offset = ((insn >> 4) & 0xF0u) | (insn & 0xFu);
    const uint32_t base = rn == 15u ? pc + 8u : reg(cpu, rn);
    const uint32_t address = up ? base + offset : base - offset;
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
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_THUMB),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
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

    /* BX is in the 000 space and the register-offset load/store form is in
     * the 011 space, so both are resolved before the space switch (the ARM
     * encoding table overloads those bit patterns with the media forms). */
    if ((insn & 0x0FFFFFF0u) == 0x012FFF10u) {
        return branch_bx(it, insn, pc);
    }
    if ((insn & 0x0C000000u) == 0x04000000u &&
        ((insn >> 25) & 1u) != 0u && ((insn >> 4) & 1u) == 0u &&
        ((insn >> 7) & 1u) == 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_LOAD_STORE_REGISTER_OFFSET),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }

    const unsigned space = (insn >> 25) & 7u;
    switch (space) {
    case 0: { /* 000: multiply, extra load/store, data-processing register,
               *      PSR transfer, swap */
        if (((insn >> 4) & 1u) != 0u) {
            if ((insn & 0x0FC000F0u) == 0x00000090u) {
                return refuse(it, pc, dq_interp_unsupported_name(
                                          DQ_INTERP_UNSUPPORTED_MULTIPLY),
                              DQ_INTERP_FAULT_UNIMPLEMENTED);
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
        if ((insn & 0x0FBF0F00u) == 0x010F0000u ||
            (insn & 0x0FB00000u) == 0x01200000u ||
            (insn & 0x0FB00000u) == 0x03200000u) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_PSR),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        return data_processing(it, insn, pc);
    }
    case 1: /* 001: data-processing immediate */
        return data_processing(it, insn, pc);
    case 2: /* 010: single word/byte load/store */
        return load_store(it, insn, pc);
    case 3: /* 011: media or undefined */
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_MEDIA),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    case 4: /* 100: block transfer */
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_BLOCK_TRANSFER),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    case 5: /* 101: branch */
        return branch(it, insn, pc);
    case 6: /* 110 */
    case 7: /* 111 */
    default:
        return coprocessor(it, insn, pc);
    }
}

dq_interp_result dq_interp_run(dq_interp *it, uint32_t budget) {
    if (it == NULL || it->cpu == NULL) {
        return DQ_INTERP_FAULT_UNIMPLEMENTED;
    }
    for (uint32_t i = 0; i < budget; i++) {
        if (it->cpu->r[15] == it->stop_pc) {
            return DQ_INTERP_STOP;
        }
        const dq_interp_result result = dq_interp_step(it);
        if (result != DQ_INTERP_OK) {
            return result;
        }
    }
    return DQ_INTERP_BUDGET;
}
