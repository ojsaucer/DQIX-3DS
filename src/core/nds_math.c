/* ARM9 divider and square root (0x04000280..0x040002BF).
 *
 * Every branch below is melonDS `NDS::DivDone` / `NDS::SqrtDone` reproduced for
 * the DS hardware's documented behaviour (GBATEK "DS Maths"). Nothing is tuned
 * to make a guest agree: the zero-denominator quotient sign, the -MAX/-1 case,
 * the "DIV0 when the full 64-bit denominator is zero" rule and the 16/32-step
 * square root are the emulator's own rules.
 */
#include "dqix3ds/nds_math.h"

#include <string.h>

static uint32_t get_le(const uint8_t *src, uint32_t offset, uint32_t width) {
    uint32_t value = 0;
    for (uint32_t i = 0; i < width; ++i) {
        value |= (uint32_t)src[offset + i] << (8u * i);
    }
    return value;
}

static void put_le(uint8_t *dst, uint32_t offset, uint32_t width,
                   uint32_t value) {
    for (uint32_t i = 0; i < width; ++i) {
        dst[offset + i] = (uint8_t)(value >> (8u * i));
    }
}

static void put_u64(uint8_t *dst, uint64_t value) {
    put_le(dst, 0u, 4u, (uint32_t)value);
    put_le(dst, 4u, 4u, (uint32_t)(value >> 32));
}

static uint64_t get_u64(const uint8_t *src) {
    return (uint64_t)get_le(src, 0u, 4u) |
           ((uint64_t)get_le(src, 4u, 4u) << 32);
}

static void div_done(dq_nds_math *math) {
    const uint8_t *numer = &math->regs[DQ_NDS_MATH_DIV_NUMER];
    const uint8_t *denom = &math->regs[DQ_NDS_MATH_DIV_DENOM];
    const uint32_t mode = get_le(math->regs, DQ_NDS_MATH_DIVCNT, 2u) & 3u;
    uint64_t quotient = 0;
    uint64_t remainder = 0;

    if (mode == 0u) {
        /* 32/32: both operands are the low word, sign-extended. */
        const int32_t num = (int32_t)get_le(numer, 0u, 4u);
        const int32_t den = (int32_t)get_le(denom, 0u, 4u);
        if (den == 0) {
            /* Division by zero: +1 for a negative numerator, -1 otherwise,
             * and the numerator comes back as the remainder. */
            quotient = (num < 0) ? 1u : (uint64_t)(int64_t)-1;
            remainder = (uint64_t)(int64_t)num;
        } else if (num == INT32_MIN && den == -1) {
            quotient = 0x80000000u; /* melonDS leaves the remainder untouched */
        } else {
            quotient = (uint64_t)(int64_t)(num / den);
            remainder = (uint64_t)(int64_t)(num % den);
        }
    } else {
        /* Modes 1 and 3 are 64/32; mode 2 is 64/64. */
        const int64_t num = (int64_t)get_u64(numer);
        const int64_t den =
            (mode == 2u) ? (int64_t)get_u64(denom)
                         : (int64_t)(int32_t)get_le(denom, 0u, 4u);
        if (den == 0) {
            quotient = (num < 0) ? 1u : (uint64_t)(int64_t)-1;
            remainder = (uint64_t)num;
        } else if (num == INT64_MIN && den == -1) {
            quotient = 0x8000000000000000u;
            remainder = 0u;
        } else {
            quotient = (uint64_t)(num / den);
            remainder = (uint64_t)(num % den);
        }
    }

    put_u64(math->quotient, quotient);
    put_u64(math->remainder, remainder);
    /* DIV0 is set from the full 64-bit denominator in every mode, which is
     * melonDS's rule and not a 32-bit test. */
    uint16_t control = (uint16_t)get_le(math->regs, DQ_NDS_MATH_DIVCNT, 2u);
    if ((get_u64(denom)) == 0u) {
        control |= 0x4000u;
    } else {
        control &= (uint16_t)~0x4000u;
    }
    control &= (uint16_t)~0x8000u; /* this model completes immediately */
    put_le(math->regs, DQ_NDS_MATH_DIVCNT, 2u, control);
}

static void sqrt_done(dq_nds_math *math) {
    const uint16_t control =
        (uint16_t)get_le(math->regs, DQ_NDS_MATH_SQRTCNT, 2u);
    const uint64_t param = get_u64(&math->regs[DQ_NDS_MATH_SQRT_PARAM]);
    uint64_t val = 0;
    uint32_t nbits = 0;
    uint32_t topshift = 0;
    if ((control & 1u) != 0u) {
        val = param;
        nbits = 32u;
        topshift = 62u;
    } else {
        val = (uint64_t)get_le(&math->regs[DQ_NDS_MATH_SQRT_PARAM], 0u, 4u);
        nbits = 16u;
        topshift = 30u;
    }

    uint32_t res = 0;
    uint64_t rem = 0;
    for (uint32_t i = 0; i < nbits; ++i) {
        rem = (rem << 2) + ((val >> topshift) & 0x3u);
        val <<= 2;
        res <<= 1;
        const uint32_t prod = (res << 1) + 1u;
        if (rem >= prod) {
            rem -= prod;
            ++res;
        }
    }
    put_le(math->sqrt_result, 0u, 4u, res);
    put_le(math->regs, DQ_NDS_MATH_SQRTCNT, 2u, control & (uint16_t)~0x8000u);
}

void dq_nds_math_reset(dq_nds_math *math) {
    memset(math, 0, sizeof *math);
    /* DIVCNT and SQRTCNT start at zero with DIV0 clear, which is what the
     * freshly-zeroed registers already say. */
}

static bool in_range(uint32_t addr, uint32_t width) {
    if (addr < DQ_NDS_MATH_BASE) return false;
    const uint32_t off = addr - DQ_NDS_MATH_BASE;
    if (off + width > DQ_NDS_MATH_SIZE) return false;
    return width == 1u || width == 2u || width == 4u;
}

static bool overlaps(uint32_t off, uint32_t width, uint32_t start,
                     uint32_t end) {
    return off < end && (off + width) > start;
}

bool dq_nds_math_read(const dq_nds_math *math, uint32_t addr, uint32_t width,
                      uint32_t *value) {
    if (!in_range(addr, width)) return false;
    const uint32_t off = addr - DQ_NDS_MATH_BASE;
    /* Results are read-only views of the last operation. */
    const struct {
        uint32_t offset;
        const uint8_t *bytes;
        uint32_t size;
    } views[] = {
        {DQ_NDS_MATH_DIV_RESULT, math->quotient, 8u},
        {DQ_NDS_MATH_DIVREM_RESULT, math->remainder, 8u},
        {DQ_NDS_MATH_SQRT_RESULT, math->sqrt_result, 4u},
    };
    for (unsigned i = 0; i < sizeof views / sizeof views[0]; ++i) {
        if (off >= views[i].offset && off + width <= views[i].offset + views[i].size) {
            *value = get_le(views[i].bytes, off - views[i].offset, width);
            return true;
        }
    }
    uint32_t raw = get_le(math->regs, off, width);
    if (overlaps(off, width, DQ_NDS_MATH_DIVCNT, DQ_NDS_MATH_DIVCNT + 2u)) {
        raw &= ~0x8000u; /* busy is always clear in this model */
    }
    if (overlaps(off, width, DQ_NDS_MATH_SQRTCNT, DQ_NDS_MATH_SQRTCNT + 2u)) {
        raw &= ~0x8000u;
    }
    *value = raw;
    return true;
}

bool dq_nds_math_write(dq_nds_math *math, uint32_t addr, uint32_t width,
                       uint32_t value) {
    if (!in_range(addr, width)) return false;
    const uint32_t off = addr - DQ_NDS_MATH_BASE;
    put_le(math->regs, off, width, value);
    /* The divider starts on any write to DIVCNT, DIV_NUMER or DIV_DENOM; the
     * square root on any write to SQRTCNT or SQRT_PARAM (melonDS). */
    if (overlaps(off, width, DQ_NDS_MATH_DIVCNT, DQ_NDS_MATH_DIVCNT + 2u) ||
        overlaps(off, width, DQ_NDS_MATH_DIV_NUMER,
                 DQ_NDS_MATH_DIV_DENOM + 8u)) {
        div_done(math);
    }
    if (overlaps(off, width, DQ_NDS_MATH_SQRTCNT, DQ_NDS_MATH_SQRTCNT + 2u) ||
        overlaps(off, width, DQ_NDS_MATH_SQRT_PARAM,
                 DQ_NDS_MATH_SQRT_PARAM + 8u)) {
        sqrt_done(math);
    }
    return true;
}
