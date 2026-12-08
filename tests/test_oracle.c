/* Native-vs-oracle differential tests (priority 10).
 *
 * The state fixture is the same synthetic melonDS layout the state reader's
 * tests build (Savestate.cpp header, "NDSG" with a u32 config and 16 MiB of
 * MainRAM, "ARM9" with Cycles/Halted/R[16]/CPSR); the digest constant comes from
 * tools/fnv_ref.py over ram[i] = (i * 31 + 7) & 0xFF.
 */
#include "harness.h"

#include "dqix3ds/mln_state.h"
#include "dqix3ds/oracle.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NDSG_TOTAL (16u + 4u + DQ_MLN_MAIN_RAM_SIZE)
#define ARM9_TOTAL 92u
#define FIXTURE_TOTAL (16u + NDSG_TOTAL + ARM9_TOTAL)

#define EXPECTED_RAM_DIGEST 0x9D1C9DC5u
#define FIXTURE_PC 0x020C9BFCu
#define FIXTURE_CPSR 0x0000001Fu

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)(v >> 24);
}

static uint8_t *build_state(uint32_t pc, uint32_t cpsr) {
    uint8_t *buf = (uint8_t *)calloc(1, FIXTURE_TOTAL);
    if (buf == NULL) {
        return NULL;
    }
    memcpy(buf, "MELN", 4u);
    put16(buf + 4, DQ_MLN_MAJOR);
    put16(buf + 6, DQ_MLN_MINOR);
    put32(buf + 8, FIXTURE_TOTAL);

    size_t at = 16u;
    memcpy(buf + at, "NDSG", 4u);
    put32(buf + at + 4, NDSG_TOTAL);
    put32(buf + at + 16, 0x00000001u);
    uint8_t *ram = buf + at + 20u;
    for (uint32_t i = 0; i < DQ_MLN_MAIN_RAM_SIZE; ++i) {
        ram[i] = (uint8_t)((i * 31u + 7u) & 0xFFu);
    }
    at += NDSG_TOTAL;

    memcpy(buf + at, "ARM9", 4u);
    put32(buf + at + 4, ARM9_TOTAL);
    uint8_t *cpu = buf + at + 16u;
    put32(cpu + 0u, 1234567u);
    put32(cpu + 4u, 1u); /* halted, like the measured captures */
    for (unsigned r = 0; r < 16u; ++r) {
        put32(cpu + 8u + r * 4u, 0x100u + r);
    }
    put32(cpu + 8u + 15u * 4u, pc); /* R[15] */
    put32(cpu + 8u + 16u * 4u, cpsr);
    return buf;
}

static dq_oracle_native native_tuple(void) {
    dq_oracle_native native;
    memset(&native, 0, sizeof native);
    native.pc = FIXTURE_PC;
    native.cpsr = FIXTURE_CPSR;
    native.ram_digest = EXPECTED_RAM_DIGEST;
    native.ram_size = DQ_MLN_MAIN_RAM_SIZE;
    native.has_ram = true;
    return native;
}

TEST_CASE(test_oracle_identical_tuple_matches) {
    uint8_t *buf = build_state(FIXTURE_PC, FIXTURE_CPSR);
    CHECK(buf != NULL);
    if (buf == NULL) {
        return;
    }
    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    CHECK(dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    const dq_oracle_native native = native_tuple();
    dq_oracle_diff diff;
    CHECK(dq_oracle_compare(&state, &native, &diff, &err));
    CHECK_EQ_INT(diff.state_pc, FIXTURE_PC);
    CHECK_EQ_INT(diff.state_cpsr, FIXTURE_CPSR);
    CHECK_EQ_INT(diff.state_digest, EXPECTED_RAM_DIGEST);
    CHECK_EQ_INT(diff.pc, DQ_ORACLE_MATCH);
    CHECK_EQ_INT(diff.cpsr, DQ_ORACLE_MATCH);
    CHECK_EQ_INT(diff.ram, DQ_ORACLE_MATCH);
    CHECK(strstr(diff.meaning, "identical") != NULL);
    free(buf);
}

TEST_CASE(test_oracle_names_a_different_execution_point) {
    uint8_t *buf = build_state(FIXTURE_PC, FIXTURE_CPSR);
    CHECK(buf != NULL);
    if (buf == NULL) {
        return;
    }
    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    CHECK(dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));

    /* Different pc: the runs are elsewhere, so memory is not compared. */
    dq_oracle_native native = native_tuple();
    native.pc = FIXTURE_PC + 4u;
    dq_oracle_diff diff;
    CHECK(dq_oracle_compare(&state, &native, &diff, &err));
    CHECK_EQ_INT(diff.pc, DQ_ORACLE_MISMATCH);
    CHECK(strstr(diff.meaning, "different execution point") != NULL);

    /* Same pc, different mode: still a different execution state. */
    native = native_tuple();
    native.cpsr = 0x00000013u; /* SVC instead of SYS */
    CHECK(dq_oracle_compare(&state, &native, &diff, &err));
    CHECK_EQ_INT(diff.pc, DQ_ORACLE_MATCH);
    CHECK_EQ_INT(diff.cpsr, DQ_ORACLE_MISMATCH);
    CHECK(strstr(diff.meaning, "different execution state") != NULL);
    free(buf);
}

TEST_CASE(test_oracle_refuses_to_compare_a_different_ram_extent) {
    uint8_t *buf = build_state(FIXTURE_PC, FIXTURE_CPSR);
    CHECK(buf != NULL);
    if (buf == NULL) {
        return;
    }
    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    CHECK(dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));

    /* A digest over a different byte range answers a different question. */
    dq_oracle_native native = native_tuple();
    native.ram_size = DQ_MLN_MAIN_RAM_SIZE / 2u;
    dq_oracle_diff diff;
    CHECK(dq_oracle_compare(&state, &native, &diff, &err));
    CHECK_EQ_INT(diff.ram, DQ_ORACLE_NOT_COMPARABLE);
    CHECK(strstr(diff.meaning, "different extent") != NULL);

    /* No native digest at all is "not comparable", never "equal". */
    native = native_tuple();
    native.has_ram = false;
    CHECK(dq_oracle_compare(&state, &native, &diff, &err));
    CHECK_EQ_INT(diff.ram, DQ_ORACLE_NOT_COMPARABLE);
    CHECK(strstr(diff.meaning, "not compared") != NULL);

    /* Same pc, same cpsr, same extent, different bytes. */
    native = native_tuple();
    native.ram_digest ^= 1u;
    CHECK(dq_oracle_compare(&state, &native, &diff, &err));
    CHECK_EQ_INT(diff.pc, DQ_ORACLE_MATCH);
    CHECK_EQ_INT(diff.ram, DQ_ORACLE_MISMATCH);
    CHECK(strstr(diff.meaning, "different memory contents") != NULL);
    free(buf);
}

void test_oracle_all(void) {
    test_oracle_identical_tuple_matches();
    test_oracle_names_a_different_execution_point();
    test_oracle_refuses_to_compare_a_different_ram_extent();
}
