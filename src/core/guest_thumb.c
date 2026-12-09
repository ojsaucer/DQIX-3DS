#include "dqix3ds/guest_thumb.h"

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/guest_cpu.h"

/* ARMv4T Thumb, one instruction at a time (CTR-284). Encodings are the ARM
 * ARM's; the groups covered are listed in guest_thumb.h. */

static dq_interp_result refuse(dq_interp *it, uint32_t pc, const char *detail,
                               dq_interp_result result) {
    it->fault_pc = pc;
    it->detail = detail;
    return result;
}

static dq_interp_result refuse_bus(dq_interp *it, uint32_t pc, uint32_t addr,
                                   unsigned width, bool write) {
    it->fault_addr = addr;
    it->fault_width = width;
    it->fault_write = write;
    return refuse(it, pc, "bus", DQ_INTERP_FAULT_BUS);
}

static uint32_t reg(const dq_guest_cpu *cpu, unsigned index) {
    return cpu->r[index & 0xFu];
}

static void set_reg(dq_guest_cpu *cpu, unsigned index, uint32_t value) {
    cpu->r[index & 0xFu] = value;
}

static void set_flags(dq_guest_cpu *cpu, uint32_t nzcv) {
    cpu->cpsr = (cpu->cpsr & ~0xF0000000u) | (nzcv & 0xF0000000u);
}

static bool cond_passed(const dq_guest_cpu *cpu, unsigned cond) {
    const bool n = (cpu->cpsr & DQ_CPSR_N_BIT) != 0u;
    const bool z = (cpu->cpsr & DQ_CPSR_Z_BIT) != 0u;
    const bool c = (cpu->cpsr & DQ_CPSR_C_BIT) != 0u;
    const bool v = (cpu->cpsr & DQ_CPSR_V_BIT) != 0u;
    switch (cond) {
        case 0x0: return z;
        case 0x1: return !z;
        case 0x2: return c;
        case 0x3: return !c;
        case 0x4: return n;
        case 0x5: return !n;
        case 0x6: return v;
        case 0x7: return !v;
        case 0x8: return c && !z;
        case 0x9: return !c || z;
        case 0xA: return n == v;
        case 0xB: return n != v;
        case 0xC: return !z && n == v;
        case 0xD: return z || n != v;
        default: return true; /* 0xE */
    }
}

static uint32_t nz(uint32_t value) {
    uint32_t flags = 0u;
    if (value == 0u) {
        flags |= DQ_CPSR_Z_BIT;
    }
    if ((value & 0x80000000u) != 0u) {
        flags |= DQ_CPSR_N_BIT;
    }
    return flags;
}

/* NZCV for a + ~b + carry_in, which also covers a - b with carry_in 1. */
static uint32_t sub_flags(uint32_t a, uint32_t b, uint32_t result,
                          uint32_t carry_in) {
    uint32_t flags = nz(result);
    const uint64_t wide = (uint64_t)a + (uint64_t)(~b) + carry_in;
    if ((wide >> 32) != 0u) {
        flags |= DQ_CPSR_C_BIT;
    }
    if (((a ^ b) & (a ^ result) & 0x80000000u) != 0u) {
        flags |= DQ_CPSR_V_BIT;
    }
    return flags;
}

static uint32_t add_flags(uint32_t a, uint32_t b, uint32_t result,
                          uint32_t carry_in) {
    uint32_t flags = nz(result);
    const uint64_t wide = (uint64_t)a + (uint64_t)b + carry_in;
    if ((wide >> 32) != 0u) {
        flags |= DQ_CPSR_C_BIT;
    }
    if (((a ^ result) & (b ^ result) & 0x80000000u) != 0u) {
        flags |= DQ_CPSR_V_BIT;
    }
    return flags;
}

static bool carry_of(const dq_guest_cpu *cpu) {
    return (cpu->cpsr & DQ_CPSR_C_BIT) != 0u;
}

static uint32_t shl(uint32_t value, unsigned amount, bool *carry) {
    if (amount == 0u) {
        return value;
    }
    if (amount < 32u) {
        *carry = ((value >> (32u - amount)) & 1u) != 0u;
        return value << amount;
    }
    *carry = amount == 32u && (value & 1u) != 0u;
    return 0u;
}

static uint32_t shr(uint32_t value, unsigned amount, bool *carry) {
    if (amount == 0u) {
        return value;
    }
    if (amount < 32u) {
        *carry = ((value >> (amount - 1u)) & 1u) != 0u;
        return value >> amount;
    }
    *carry = (value & 0x80000000u) != 0u;
    return 0u;
}

static uint32_t sar(uint32_t value, unsigned amount, bool *carry) {
    const bool sign = (value & 0x80000000u) != 0u;
    if (amount == 0u) {
        return value;
    }
    if (amount < 32u) {
        *carry = ((value >> (amount - 1u)) & 1u) != 0u;
        const uint32_t shifted = value >> amount;
        return sign ? (shifted | (0xFFFFFFFFu << (32u - amount))) : shifted;
    }
    *carry = sign;
    return sign ? 0xFFFFFFFFu : 0u;
}

static uint32_t ror(uint32_t value, unsigned amount, bool *carry) {
    amount &= 31u;
    if (amount == 0u) {
        *carry = (value & 0x80000000u) != 0u;
        return value;
    }
    *carry = ((value >> (amount - 1u)) & 1u) != 0u;
    return (value >> amount) | (value << (32u - amount));
}

static dq_interp_result load_word(dq_interp *it, uint32_t pc, uint32_t addr,
                                  unsigned r) {
    uint32_t value = 0u;
    if (!dq_bus_read32(it->bus, addr, &value)) {
        return refuse_bus(it, pc, addr, 4u, false);
    }
    set_reg(it->cpu, r, value);
    return DQ_INTERP_OK;
}

static dq_interp_result store_word(dq_interp *it, uint32_t pc, uint32_t addr,
                                   uint32_t value) {
    if (!dq_bus_write32(it->bus, addr, value)) {
        return refuse_bus(it, pc, addr, 4u, true);
    }
    return DQ_INTERP_OK;
}

static dq_interp_result load_byte(dq_interp *it, uint32_t pc, uint32_t addr,
                                  unsigned r, bool sign) {
    uint8_t value = 0u;
    if (!dq_bus_read8(it->bus, addr, &value)) {
        return refuse_bus(it, pc, addr, 1u, false);
    }
    set_reg(it->cpu, r, sign ? (uint32_t)(int32_t)(int8_t)value : (uint32_t)value);
    return DQ_INTERP_OK;
}

static dq_interp_result store_byte(dq_interp *it, uint32_t pc, uint32_t addr,
                                   uint32_t value) {
    if (!dq_bus_write8(it->bus, addr, (uint8_t)value)) {
        return refuse_bus(it, pc, addr, 1u, true);
    }
    return DQ_INTERP_OK;
}

static dq_interp_result load_half(dq_interp *it, uint32_t pc, uint32_t addr,
                                  unsigned r, bool sign) {
    uint16_t value = 0u;
    if (!dq_bus_read16(it->bus, addr, &value)) {
        return refuse_bus(it, pc, addr, 2u, false);
    }
    set_reg(it->cpu, r,
            sign ? (uint32_t)(int32_t)(int16_t)value : (uint32_t)value);
    return DQ_INTERP_OK;
}

static dq_interp_result store_half(dq_interp *it, uint32_t pc, uint32_t addr,
                                   uint32_t value) {
    if (!dq_bus_write16(it->bus, addr, (uint16_t)value)) {
        return refuse_bus(it, pc, addr, 2u, true);
    }
    return DQ_INTERP_OK;
}

static dq_interp_result alu(dq_interp *it, uint16_t insn) {
    dq_guest_cpu *cpu = it->cpu;
    const unsigned op = (insn >> 6) & 0xFu;
    const unsigned rdn = insn & 0x7u;
    const unsigned rs = (insn >> 3) & 0x7u;
    const uint32_t a = reg(cpu, rdn);
    const uint32_t b = reg(cpu, rs);
    const bool carry_in = carry_of(cpu);
    bool carry = carry_in;
    uint32_t value = 0u;
    switch (op) {
        case 0x0: value = a & b; set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry_in ? DQ_CPSR_C_BIT : 0u)); break;
        case 0x1: value = a ^ b; set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry_in ? DQ_CPSR_C_BIT : 0u)); break;
        case 0x2: value = shl(a, b & 0xFFu, &carry); set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry ? DQ_CPSR_C_BIT : 0u)); break;
        case 0x3: value = shr(a, (b & 0xFFu) == 0u ? 32u : (b & 0xFFu), &carry);
                  set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry ? DQ_CPSR_C_BIT : 0u)); break;
        case 0x4: value = sar(a, (b & 0xFFu) == 0u ? 32u : (b & 0xFFu), &carry);
                  set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry ? DQ_CPSR_C_BIT : 0u)); break;
        case 0x5: value = a + b + (carry_in ? 1u : 0u); set_reg(cpu, rdn, value);
                  set_flags(cpu, add_flags(a, b, value, carry_in ? 1u : 0u)); break;
        case 0x6: value = a - b - (carry_in ? 0u : 1u); set_reg(cpu, rdn, value);
                  set_flags(cpu, sub_flags(a, b, value, carry_in ? 1u : 0u)); break;
        case 0x7: value = ror(a, b & 0xFFu, &carry); set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry ? DQ_CPSR_C_BIT : 0u)); break;
        case 0x8: set_flags(cpu, nz(a & b) | (carry_in ? DQ_CPSR_C_BIT : 0u)); break;
        case 0x9: value = 0u - b; set_reg(cpu, rdn, value);
                  set_flags(cpu, sub_flags(0u, b, value, 1u)); break;
        case 0xA: set_flags(cpu, sub_flags(a, b, a - b, 1u)); break;
        case 0xB: set_flags(cpu, add_flags(a, b, a + b, 0u)); break;
        case 0xC: value = a | b; set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry_in ? DQ_CPSR_C_BIT : 0u)); break;
        case 0xD: value = a * b; set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry_in ? DQ_CPSR_C_BIT : 0u)); break;
        case 0xE: value = a & ~b; set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry_in ? DQ_CPSR_C_BIT : 0u)); break;
        default:  value = ~b; set_reg(cpu, rdn, value);
                  set_flags(cpu, nz(value) | (carry_in ? DQ_CPSR_C_BIT : 0u)); break;
    }
    return DQ_INTERP_OK;
}

dq_interp_result dq_thumb_step(dq_interp *it) {
    if (it == NULL || it->cpu == NULL || it->bus == NULL) {
        return DQ_INTERP_FAULT_UNIMPLEMENTED;
    }
    dq_guest_cpu *cpu = it->cpu;
    it->fault_pc = 0;
    it->detail = NULL;
    it->fault_addr = 0u;
    it->fault_width = 0u;
    it->fault_write = false;

    const uint32_t pc = cpu->r[15] & ~1u;
    if ((cpu->cpsr & DQ_CPSR_T_BIT) == 0u) {
        return refuse(it, pc, dq_interp_unsupported_name(DQ_INTERP_UNSUPPORTED_PC),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }
    uint16_t insn = 0u;
    if (!dq_bus_read16(it->bus, pc, &insn)) {
        return refuse_bus(it, pc, pc, 2u, false);
    }
    const uint32_t next = pc + 2u;
    const uint32_t pcval = pc + 4u;
    dq_interp_result result = DQ_INTERP_OK;
    bool branch = false;
    uint32_t target = 0u;

    if ((insn & 0xE000u) == 0x0000u) { /* 000x */
        const unsigned op = (insn >> 11) & 0x3u;
        const unsigned rdn = insn & 0x7u;
        const unsigned rs = (insn >> 3) & 0x7u;
        if (op == 0x3u) { /* add/subtract register or 3-bit immediate */
            const bool immediate = (insn & 0x0400u) != 0u;
            const bool sub = (insn & 0x0200u) != 0u;
            const uint32_t a = reg(cpu, rs);
            const uint32_t b =
                immediate ? (uint32_t)((insn >> 6) & 0x7u)
                          : reg(cpu, (insn >> 6) & 0x7u);
            const uint32_t value = sub ? a - b : a + b;
            set_reg(cpu, rdn, value);
            set_flags(cpu, sub ? sub_flags(a, b, value, 1u)
                               : add_flags(a, b, value, 0u));
        } else {
            const unsigned amount = (insn >> 6) & 0x1Fu;
            bool carry = carry_of(cpu);
            const uint32_t a = reg(cpu, rs);
            uint32_t value = a;
            if (op == 0x0u) {
                value = shl(a, amount, &carry);
            } else if (op == 0x1u) {
                value = shr(a, amount == 0u ? 32u : amount, &carry);
            } else {
                value = sar(a, amount == 0u ? 32u : amount, &carry);
            }
            set_reg(cpu, rdn, value);
            set_flags(cpu, nz(value) | (carry ? DQ_CPSR_C_BIT : 0u));
        }
    } else if ((insn & 0xE000u) == 0x2000u) { /* 001x: imm8 */
        const unsigned op = (insn >> 11) & 0x3u;
        const unsigned rd = (insn >> 8) & 0x7u;
        const uint32_t imm = (uint32_t)(insn & 0xFFu);
        const uint32_t a = reg(cpu, rd);
        if (op == 0x0u) {
            set_reg(cpu, rd, imm);
            set_flags(cpu, nz(imm));
        } else if (op == 0x1u) {
            set_flags(cpu, sub_flags(a, imm, a - imm, 1u));
        } else if (op == 0x2u) {
            const uint32_t value = a + imm;
            set_reg(cpu, rd, value);
            set_flags(cpu, add_flags(a, imm, value, 0u));
        } else {
            const uint32_t value = a - imm;
            set_reg(cpu, rd, value);
            set_flags(cpu, sub_flags(a, imm, value, 1u));
        }
    } else if ((insn & 0xFC00u) == 0x4000u) { /* 010000: ALU */
        result = alu(it, insn);
    } else if ((insn & 0xFC00u) == 0x4400u) { /* 010001: hi reg / BX */
        const unsigned op = (insn >> 8) & 0x3u;
        const unsigned rd_full = ((insn >> 8) & 0x7u) | (((insn >> 7) & 1u) << 3);
        const unsigned rs_full = ((insn >> 3) & 0x7u) | (((insn >> 6) & 1u) << 3);
        if (op == 0x3u) {
            const uint32_t to = reg(cpu, rs_full);
            if ((to & 1u) != 0u) {
                cpu->cpsr |= DQ_CPSR_T_BIT;
            } else {
                cpu->cpsr &= ~DQ_CPSR_T_BIT;
            }
            branch = true;
            target = to & ~1u;
        } else if (op == 0x0u) {
            set_reg(cpu, rd_full, reg(cpu, rd_full) + reg(cpu, rs_full));
        } else if (op == 0x1u) {
            const uint32_t a = reg(cpu, rd_full);
            const uint32_t b = reg(cpu, rs_full);
            set_flags(cpu, sub_flags(a, b, a - b, 1u));
        } else {
            set_reg(cpu, rd_full, reg(cpu, rs_full));
        }
    } else if ((insn & 0xF800u) == 0x4800u) { /* 01001: LDR Rd,[PC,#imm8*4] */
        const uint32_t addr = (pcval & ~3u) + ((uint32_t)(insn & 0xFFu) << 2);
        result = load_word(it, pc, addr, (insn >> 8) & 0x7u);
    } else if ((insn & 0xF000u) == 0x5000u) { /* 0101: reg offset */
        const unsigned op = (insn >> 9) & 0x7u;
        const unsigned r = insn & 0x7u;
        const uint32_t addr = reg(cpu, (insn >> 3) & 0x7u) +
                              reg(cpu, (insn >> 6) & 0x7u);
        const uint32_t value = reg(cpu, r);
        switch (op) {
            case 0x0: result = store_word(it, pc, addr, value); break;
            case 0x1: result = load_word(it, pc, addr, r); break;
            case 0x2: result = store_byte(it, pc, addr, value); break;
            case 0x3: result = load_byte(it, pc, addr, r, true); break;
            case 0x4: result = store_half(it, pc, addr, value); break;
            case 0x5: result = load_half(it, pc, addr, r, false); break;
            case 0x6: result = load_byte(it, pc, addr, r, false); break;
            default:  result = load_half(it, pc, addr, r, true); break;
        }
    } else if ((insn & 0xE000u) == 0x6000u) { /* 011x: imm offsets */
        const bool byte = (insn & 0x1000u) != 0u;
        const bool load = (insn & 0x0800u) != 0u;
        const unsigned r = insn & 0x7u;
        const unsigned imm = (insn >> 6) & 0x1Fu;
        const uint32_t addr = reg(cpu, (insn >> 3) & 0x7u) +
                              (byte ? imm : imm << 2);
        if (byte) {
            result = load ? load_byte(it, pc, addr, r, false)
                          : store_byte(it, pc, addr, reg(cpu, r));
        } else {
            result = load ? load_word(it, pc, addr, r)
                          : store_word(it, pc, addr, reg(cpu, r));
        }
    } else if ((insn & 0xF000u) == 0x8000u) { /* 1000: halfword */
        const bool load = (insn & 0x0800u) != 0u;
        const unsigned r = insn & 0x7u;
        const uint32_t addr = reg(cpu, (insn >> 3) & 0x7u) +
                              (((uint32_t)(insn >> 6) & 0x1Fu) << 1);
        result = load ? load_half(it, pc, addr, r, false)
                      : store_half(it, pc, addr, reg(cpu, r));
    } else if ((insn & 0xF000u) == 0x9000u) { /* 1001: SP-relative */
        const bool load = (insn & 0x0800u) != 0u;
        const unsigned r = (insn >> 8) & 0x7u;
        const uint32_t addr = reg(cpu, 13u) + ((uint32_t)(insn & 0xFFu) << 2);
        result = load ? load_word(it, pc, addr, r)
                      : store_word(it, pc, addr, reg(cpu, r));
    } else if ((insn & 0xF000u) == 0xA000u) { /* 1010: load address */
        const bool sp_base = (insn & 0x0800u) != 0u;
        const uint32_t base = sp_base ? reg(cpu, 13u) : (pcval & ~3u);
        set_reg(cpu, (insn >> 8) & 0x7u,
                base + ((uint32_t)(insn & 0xFFu) << 2));
    } else if ((insn & 0xF000u) == 0xB000u) { /* 1011: push/pop or adjust SP */
        const unsigned kind = (insn >> 9) & 0x7u; /* push 010, pop 110 */
        if (kind == 0x2u || kind == 0x6u) {
            const bool pop = kind == 0x6u;
            const unsigned list = insn & 0xFFu;
            unsigned count = 0u;
            for (unsigned i = 0u; i < 8u; ++i) {
                if ((list & (1u << i)) != 0u) {
                    count++;
                }
            }
            uint32_t addr = reg(cpu, 13u);
            if (!pop) {
                addr -= count * 4u;
            }
            const uint32_t start = addr;
            for (unsigned i = 0u; i < 8u && result == DQ_INTERP_OK; ++i) {
                if ((list & (1u << i)) == 0u) {
                    continue;
                }
                if (pop) {
                    uint32_t value = 0u;
                    if (!dq_bus_read32(it->bus, addr, &value)) {
                        result = refuse_bus(it, pc, addr, 4u, false);
                    } else {
                        set_reg(cpu, i, value);
                    }
                } else if (!dq_bus_write32(it->bus, addr, reg(cpu, i))) {
                    result = refuse_bus(it, pc, addr, 4u, true);
                }
                addr += 4u;
            }
            if (result == DQ_INTERP_OK) {
                set_reg(cpu, 13u, pop ? addr : start);
            }
        } else {
            const bool negative = (insn & 0x0080u) != 0u;
            const uint32_t imm = (uint32_t)(insn & 0x7Fu) << 2;
            const uint32_t sp = reg(cpu, 13u);
            set_reg(cpu, 13u, negative ? sp - imm : sp + imm);
        }
    } else if ((insn & 0xF000u) == 0xC000u) { /* 1100: LDMIA/STMIA */
        const bool load = (insn & 0x0800u) != 0u;
        const unsigned rb = (insn >> 8) & 0x7u;
        const unsigned list = insn & 0xFFu;
        uint32_t addr = reg(cpu, rb);
        for (unsigned i = 0u; i < 8u && result == DQ_INTERP_OK; ++i) {
            if ((list & (1u << i)) == 0u) {
                continue;
            }
            if (load) {
                uint32_t value = 0u;
                if (!dq_bus_read32(it->bus, addr, &value)) {
                    result = refuse_bus(it, pc, addr, 4u, false);
                } else {
                    set_reg(cpu, i, value);
                }
            } else if (!dq_bus_write32(it->bus, addr, reg(cpu, i))) {
                result = refuse_bus(it, pc, addr, 4u, true);
            }
            addr += 4u;
        }
        if (result == DQ_INTERP_OK) {
            set_reg(cpu, rb, addr);
        }
    } else if ((insn & 0xF000u) == 0xD000u) { /* 1101: cond branch or SWI */
        const unsigned cond = (insn >> 8) & 0xFu;
        if (cond == 0xFu) {
            it->fault_pc = pc;
            it->fault_addr = (uint32_t)(insn & 0xFFu);
            it->detail = dq_interp_unsupported_name(DQ_INTERP_UNSUPPORTED_SWI);
            return DQ_INTERP_FAULT_UNIMPLEMENTED;
        }
        if (cond == 0xEu) {
            return refuse(it, pc, dq_interp_unsupported_name(
                                      DQ_INTERP_UNSUPPORTED_UNDEFINED),
                          DQ_INTERP_FAULT_UNIMPLEMENTED);
        }
        if (cond_passed(cpu, cond)) {
            const uint32_t offset = (uint32_t)(int32_t)(int8_t)(insn & 0xFFu);
            branch = true;
            target = pcval + (offset << 1);
        }
    } else if ((insn & 0xF800u) == 0xE000u) { /* 11100: B */
        const int32_t offset = ((int32_t)(int16_t)((uint16_t)(insn << 5))) >> 5;
        branch = true;
        target = pcval + ((uint32_t)offset << 1);
    } else if ((insn & 0xF800u) == 0xF000u) { /* 11110: BL high half */
        const int32_t offset =
            (int32_t)(((int32_t)(int16_t)((uint16_t)(insn << 5))) >> 5) << 12;
        set_reg(cpu, 14u, pcval + (uint32_t)offset);
    } else if ((insn & 0xF800u) == 0xF800u) { /* 11111: BL low half */
        const uint32_t to = reg(cpu, 14u) + ((uint32_t)(insn & 0x7FFu) << 1);
        set_reg(cpu, 14u, next | 1u);
        branch = true;
        target = to & ~1u;
    } else {
        return refuse(it, pc, dq_interp_unsupported_name(
                                  DQ_INTERP_UNSUPPORTED_UNDEFINED),
                      DQ_INTERP_FAULT_UNIMPLEMENTED);
    }

    if (result != DQ_INTERP_OK) {
        return result;
    }
    cpu->r[15] = branch ? target : next;
    it->executed++;
    return DQ_INTERP_OK;
}
