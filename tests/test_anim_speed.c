/* The experimental animation-delta scale (docs/re/OVERLAY_025_ANIMATION.md Hook
 * A). What these tests prove is only the mechanism: off and identity write
 * nothing, a factor scales the one field once per distinct value, and bad input is
 * refused. They do not prove that a factor leaves battle simulation unchanged —
 * it does not: animation completion is derived from this clock and battle states
 * advance on it (see dqix3ds/anim_speed.h and section 10 of the record). */
#include "harness.h"

#include "dqix3ds/anim_speed.h"
#include "dqix3ds/memory.h"

#include <stdint.h>
#include <string.h>

#define TEST_BASE 0x02000000u

static uint8_t g_ram[256];
static dq_bus g_bus;

static bool make_bus(void) {
    memset(g_ram, 0, sizeof g_ram);
    return dq_bus_init(&g_bus, g_ram, sizeof g_ram, TEST_BASE);
}

static uint32_t read_word(uint32_t address) {
    uint32_t value = 0u;
    CHECK(dq_bus_read32(&g_bus, address, &value));
    return value;
}

static void write_word(uint32_t address, uint32_t value) {
    CHECK(dq_bus_write32(&g_bus, address, value));
}

TEST_CASE(test_anim_speed_off_writes_nothing) {
    CHECK(make_bus());
    dq_anim_speed speed;
    /* A zero address is the documented "off" and still succeeds. */
    CHECK(dq_anim_speed_configure(&speed, 0u, 0x2000u));
    CHECK(!dq_anim_speed_is_active(&speed));
    write_word(TEST_BASE + 0x40u, 0x0F00u);
    CHECK(!dq_anim_speed_apply(&speed, &g_bus));
    CHECK_EQ_INT(read_word(TEST_BASE + 0x40u), 0x0F00u);
}

TEST_CASE(test_anim_speed_identity_writes_nothing) {
    CHECK(make_bus());
    dq_anim_speed speed;
    CHECK(dq_anim_speed_configure(&speed, TEST_BASE + 0x40u,
                                  DQ_ANIM_SPEED_IDENTITY));
    CHECK(!dq_anim_speed_is_active(&speed));
    write_word(TEST_BASE + 0x40u, 0x0F37u);
    CHECK(!dq_anim_speed_apply(&speed, &g_bus));
    CHECK_EQ_INT(read_word(TEST_BASE + 0x40u), 0x0F37u);
    CHECK_EQ_INT(dq_anim_speed_scale(1234, DQ_ANIM_SPEED_IDENTITY), 1234);
}

TEST_CASE(test_anim_speed_scales_only_its_field) {
    CHECK(make_bus());
    dq_anim_speed speed;
    CHECK(dq_anim_speed_configure(&speed, TEST_BASE + 0x40u, 0x2000u));
    CHECK(dq_anim_speed_is_active(&speed));
    write_word(TEST_BASE + 0x40u, 0x1000u);
    write_word(TEST_BASE + 0x44u, 0x1000u);
    CHECK(dq_anim_speed_apply(&speed, &g_bus));
    CHECK_EQ_INT(read_word(TEST_BASE + 0x40u), 0x2000u);
    CHECK_EQ_INT(read_word(TEST_BASE + 0x44u), 0x1000u);
}

TEST_CASE(test_anim_speed_does_not_compound) {
    CHECK(make_bus());
    dq_anim_speed speed;
    CHECK(dq_anim_speed_configure(&speed, TEST_BASE + 0x40u, 0x2000u));
    write_word(TEST_BASE + 0x40u, 0x1000u);
    CHECK(dq_anim_speed_apply(&speed, &g_bus));
    CHECK_EQ_INT(read_word(TEST_BASE + 0x40u), 0x2000u);
    /* Between guest writes the same value must not be scaled again. */
    CHECK(!dq_anim_speed_apply(&speed, &g_bus));
    CHECK(!dq_anim_speed_apply(&speed, &g_bus));
    CHECK_EQ_INT(read_word(TEST_BASE + 0x40u), 0x2000u);
    /* A new guest value is scaled again, from the guest's value. */
    write_word(TEST_BASE + 0x40u, 0x0800u);
    CHECK(dq_anim_speed_apply(&speed, &g_bus));
    CHECK_EQ_INT(read_word(TEST_BASE + 0x40u), 0x1000u);
}

TEST_CASE(test_anim_speed_rounds_down_by_half) {
    /* (raw * factor + 0x800) >> 12, the documented fix4.12 rounding. */
    CHECK_EQ_INT(dq_anim_speed_scale(0x1001, 0x800), 0x801);
    CHECK_EQ_INT(dq_anim_speed_scale(0x0F00, 0x1000), 0x0F00);
    CHECK_EQ_INT(dq_anim_speed_scale(0x0F00, 0x1800), 0x1680);
}

TEST_CASE(test_anim_speed_saturates) {
    CHECK_EQ_INT(dq_anim_speed_scale(0x7FFFFFFF, 0x2000), 0x7FFFFFFF);
    CHECK_EQ_INT(dq_anim_speed_scale((int32_t)0x80000000u, 0x2000),
                 (int32_t)0x80000000u);
}

TEST_CASE(test_anim_speed_refuses_bad_input) {
    dq_anim_speed speed;
    CHECK(!dq_anim_speed_configure(NULL, TEST_BASE, 0x2000u));
    CHECK(!dq_anim_speed_configure(&speed, TEST_BASE + 0x41u, 0x2000u));
    CHECK(!dq_anim_speed_configure(&speed, TEST_BASE, 0u));
    CHECK(!dq_anim_speed_is_active(&speed));
    CHECK(!dq_anim_speed_is_active(NULL));
    CHECK(!dq_anim_speed_apply(NULL, &g_bus));
    dq_anim_speed off;
    CHECK(dq_anim_speed_configure(&off, 0u, DQ_ANIM_SPEED_IDENTITY));
    CHECK(!dq_anim_speed_apply(&off, NULL));
}

void test_anim_speed_all(void) {
    test_anim_speed_off_writes_nothing();
    test_anim_speed_identity_writes_nothing();
    test_anim_speed_scales_only_its_field();
    test_anim_speed_does_not_compound();
    test_anim_speed_rounds_down_by_half();
    test_anim_speed_saturates();
    test_anim_speed_refuses_bad_input();
}
