/* ARM9 math unit tests.
 *
 * Each expectation is melonDS `NDS::DivDone` / `NDS::SqrtDone` (GBATEK "DS
 * Maths") for the same inputs; the zero-denominator sign, the -MAX/-1 results
 * and the "DIV0 from the full 64-bit denominator" rule are pinned here so a
 * later edit cannot quietly change what the guest sees.
 */
#include "harness.h"

#include "dqix3ds/nds_math.h"

#include <stdint.h>

static uint32_t rd(const dq_nds_math *math, uint32_t addr, uint32_t width) {
    uint32_t value = 0xFFFFFFFFu;
    CHECK(dq_nds_math_read(math, addr, width, &value));
    return value;
}

static void wr(dq_nds_math *math, uint32_t addr, uint32_t width,
               uint32_t value) {
    CHECK(dq_nds_math_write(math, addr, width, value));
}

TEST_CASE(test_math_block_answers_only_its_window) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    uint32_t value = 0;
    CHECK(!dq_nds_math_read(&math, 0x0400027Fu, 1u, &value));
    CHECK(!dq_nds_math_read(&math, 0x040002C0u, 4u, &value));
    CHECK(!dq_nds_math_write(&math, 0x040002BEu, 4u, 0u));
    CHECK(dq_nds_math_read(&math, 0x04000280u, 2u, &value));
}

TEST_CASE(test_math_div_32_div_32) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    wr(&math, 0x04000290u, 4u, 100u);
    wr(&math, 0x04000298u, 4u, 7u);
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), 14u);
    CHECK_EQ_INT(rd(&math, 0x040002A8u, 4u), 2u);
    CHECK_EQ_INT(rd(&math, 0x040002A4u, 4u), 0u); /* quotient is 64-bit */
}

TEST_CASE(test_math_div_negative_remainder_follows_numerator) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    wr(&math, 0x04000290u, 4u, (uint32_t)-100);
    wr(&math, 0x04000298u, 4u, 7u);
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), (uint32_t)-14);
    CHECK_EQ_INT(rd(&math, 0x040002A8u, 4u), (uint32_t)-2);
}

TEST_CASE(test_math_divide_by_zero_sign_and_div0_bit) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    wr(&math, 0x04000290u, 4u, 5u);
    wr(&math, 0x04000298u, 4u, 0u);
    /* melonDS: quotient sign is opposite the numerator, remainder = numerator. */
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), 0xFFFFFFFFu);
    CHECK_EQ_INT(rd(&math, 0x040002A8u, 4u), 5u);
    CHECK_EQ_INT(rd(&math, 0x04000280u, 2u) & 0x4000u, 0x4000u);
    CHECK_EQ_INT(rd(&math, 0x04000280u, 2u) & 0x8000u, 0u); /* completes now */

    wr(&math, 0x04000290u, 4u, (uint32_t)-5);
    wr(&math, 0x04000298u, 4u, 0u);
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), 1u);
    CHECK_EQ_INT(rd(&math, 0x040002A8u, 4u), (uint32_t)-5);
}

TEST_CASE(test_math_div0_bit_uses_full_64_bit_denominator) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    /* Low word zero, high word nonzero: not a division by zero even in mode 0. */
    wr(&math, 0x04000298u, 4u, 0u);
    wr(&math, 0x0400029Cu, 4u, 1u);
    wr(&math, 0x04000290u, 4u, 8u);
    wr(&math, 0x04000280u, 2u, 0u);
    CHECK_EQ_INT(rd(&math, 0x04000280u, 2u) & 0x4000u, 0u);
    /* Mode 0 divides the low word only, so the quotient is the zero case. */
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), 0xFFFFFFFFu);
}

TEST_CASE(test_math_int32_min_by_minus_one) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    wr(&math, 0x04000290u, 4u, 0x80000000u);
    wr(&math, 0x04000298u, 4u, 0xFFFFFFFFu);
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), 0x80000000u);
    CHECK_EQ_INT(rd(&math, 0x040002A4u, 4u), 0u);
}

TEST_CASE(test_math_int64_min_by_minus_one) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    wr(&math, 0x04000280u, 2u, 1u); /* 64/32 */
    wr(&math, 0x04000290u, 4u, 0u);
    wr(&math, 0x04000294u, 4u, 0x80000000u);
    wr(&math, 0x04000298u, 4u, 0xFFFFFFFFu);
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), 0u);
    CHECK_EQ_INT(rd(&math, 0x040002A4u, 4u), 0x80000000u);
    CHECK_EQ_INT(rd(&math, 0x040002A8u, 4u), 0u);
    CHECK_EQ_INT(rd(&math, 0x040002ACu, 4u), 0u);
}

TEST_CASE(test_math_div_64_by_32_and_64_by_64) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    wr(&math, 0x04000280u, 2u, 1u);
    wr(&math, 0x04000290u, 4u, 0u); /* numerator 1 << 32 */
    wr(&math, 0x04000294u, 4u, 1u);
    wr(&math, 0x04000298u, 4u, 2u); /* (1 << 32) / 2 = 1 << 31: low word */
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), 0x80000000u);
    CHECK_EQ_INT(rd(&math, 0x040002A4u, 4u), 0u);

    dq_nds_math_reset(&math);
    wr(&math, 0x04000280u, 2u, 2u); /* 64/64 */
    wr(&math, 0x04000290u, 4u, 0u);
    wr(&math, 0x04000294u, 4u, 1u); /* numerator 1 << 32 */
    wr(&math, 0x04000298u, 4u, 0u);
    wr(&math, 0x0400029Cu, 4u, 1u); /* denominator 1 << 32 */
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), 1u);
    CHECK_EQ_INT(rd(&math, 0x040002A4u, 4u), 0u);
}

TEST_CASE(test_math_mode_three_is_64_by_32) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    wr(&math, 0x04000280u, 2u, 3u);
    wr(&math, 0x04000290u, 4u, 0u);
    wr(&math, 0x04000294u, 4u, 2u); /* 2 << 32 */
    wr(&math, 0x04000298u, 4u, 4u); /* (2 << 32) / 4 = 1 << 31: low word */
    CHECK_EQ_INT(rd(&math, 0x040002A0u, 4u), 0x80000000u);
    CHECK_EQ_INT(rd(&math, 0x040002A4u, 4u), 0u);
}

TEST_CASE(test_math_sqrt_32_and_64) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    wr(&math, 0x040002B8u, 4u, 144u);
    CHECK_EQ_INT(rd(&math, 0x040002B4u, 4u), 12u);
    wr(&math, 0x040002B8u, 4u, 145u);
    CHECK_EQ_INT(rd(&math, 0x040002B4u, 4u), 12u);
    CHECK_EQ_INT(rd(&math, 0x040002B0u, 2u) & 0x8000u, 0u);

    dq_nds_math_reset(&math);
    wr(&math, 0x040002B0u, 2u, 1u); /* 64-bit parameter */
    wr(&math, 0x040002B8u, 4u, 0u);
    wr(&math, 0x040002BCu, 4u, 0x100u); /* 1 << 40 */
    CHECK_EQ_INT(rd(&math, 0x040002B4u, 4u), 0x100000u);
}

TEST_CASE(test_math_inputs_read_back) {
    dq_nds_math math;
    dq_nds_math_reset(&math);
    wr(&math, 0x04000290u, 4u, 0x12345678u);
    CHECK_EQ_INT(rd(&math, 0x04000290u, 4u), 0x12345678u);
    wr(&math, 0x0400029Cu, 2u, 0xBEEFu);
    CHECK_EQ_INT(rd(&math, 0x0400029Cu, 2u), 0xBEEFu);
    wr(&math, 0x04000280u, 2u, 0x0002u);
    CHECK_EQ_INT(rd(&math, 0x04000280u, 2u), 0x0002u);
}

void test_nds_math_all(void) {
    test_math_block_answers_only_its_window();
    test_math_div_32_div_32();
    test_math_div_negative_remainder_follows_numerator();
    test_math_divide_by_zero_sign_and_div0_bit();
    test_math_div0_bit_uses_full_64_bit_denominator();
    test_math_int32_min_by_minus_one();
    test_math_int64_min_by_minus_one();
    test_math_div_64_by_32_and_64_by_64();
    test_math_mode_three_is_64_by_32();
    test_math_sqrt_32_and_64();
    test_math_inputs_read_back();
}
