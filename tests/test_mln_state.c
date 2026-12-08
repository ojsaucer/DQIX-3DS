/* melonDS 1.1 savestate reader tests (priority 10).
 *
 * The fixture is built here from the layout in the pinned melonDS 1.1 source
 * (Savestate.cpp header and section table, NDS::DoSavestate's "NDSG" section
 * with a u32 config then 16 MiB of MainRAM, ARM::DoSavestate's "ARM9" section
 * with Cycles, Halted, R[16], CPSR). No state from the owner's console or
 * emulator session is used, and none is committed.
 *
 * The expected MainRAM digest is a constant produced by a second, independent
 * implementation (tools/fnv_ref.py) over the same synthetic pattern.
 */
#include "harness.h"

#include "dqix3ds/crc32.h"

#include "dqix3ds/mln_state.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NDSG_TOTAL (16u + 4u + DQ_MLN_MAIN_RAM_SIZE)
#define ARM9_TOTAL 92u
#define FIXTURE_TOTAL (16u + NDSG_TOTAL + ARM9_TOTAL)

/* tools/fnv_ref.py over ram[i] = (i * 31 + 7) & 0xFF */
#define EXPECTED_RAM_DIGEST 0x9D1C9DC5u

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

static uint8_t *build_fixture(void) {
    uint8_t *buf = (uint8_t *)calloc(1, FIXTURE_TOTAL);
    if (buf == NULL) {
        return NULL;
    }
    memcpy(buf, "MELN", 4u);
    put16(buf + 4, DQ_MLN_MAJOR);
    put16(buf + 6, DQ_MLN_MINOR);
    put32(buf + 8, FIXTURE_TOTAL);
    /* 0x0C reserved stays zero */

    size_t at = 16u;
    memcpy(buf + at, "NDSG", 4u);
    put32(buf + at + 4, NDSG_TOTAL);
    put32(buf + at + 16, 0x00000001u); /* config word */
    uint8_t *ram = buf + at + 20u;
    for (uint32_t i = 0; i < DQ_MLN_MAIN_RAM_SIZE; ++i) {
        ram[i] = (uint8_t)((i * 31u + 7u) & 0xFFu);
    }
    at += NDSG_TOTAL;

    memcpy(buf + at, "ARM9", 4u);
    put32(buf + at + 4, ARM9_TOTAL);
    uint8_t *cpu = buf + at + 16u;
    put32(cpu + 0u, 1234567u);     /* Cycles */
    put32(cpu + 4u, 0u);           /* Halted */
    for (unsigned r = 0; r < 16u; ++r) {
        put32(cpu + 8u + r * 4u, 0x100u + r); /* R[0..15] */
    }
    put32(cpu + 8u + 16u * 4u, 0x8000001Fu); /* CPSR */
    return buf;
}

TEST_CASE(test_mln_reads_header_and_sections) {
    uint8_t *buf = build_fixture();
    CHECK(buf != NULL);
    if (buf == NULL) {
        return;
    }
    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    CHECK(dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    CHECK_EQ_STR(dq_mln_error_name(err), "ok");
    CHECK_EQ_INT(state.major, 13u);
    CHECK_EQ_INT(state.minor, 0u);
    CHECK_EQ_INT(state.section_count, 2u);
    CHECK_EQ_STR(state.sections[0].magic, "NDSG");
    CHECK_EQ_INT(state.sections[0].offset, 16u + 16u);
    CHECK_EQ_INT(state.sections[0].length, 4u + DQ_MLN_MAIN_RAM_SIZE);
    CHECK_EQ_STR(state.sections[1].magic, "ARM9");
    CHECK_EQ_INT(state.sections[1].offset, 16u + NDSG_TOTAL + 16u);
    CHECK_EQ_INT(state.sections[1].length, 76u);
    CHECK_EQ_INT(dq_mln_find(&state, "NDSG"), 0);
    CHECK_EQ_INT(dq_mln_find(&state, "ARM9"), 1);
    CHECK_EQ_INT(dq_mln_find(&state, "ARM7"), -1);
    free(buf);
}

TEST_CASE(test_mln_reads_the_arm9_registers) {
    uint8_t *buf = build_fixture();
    CHECK(buf != NULL);
    if (buf == NULL) {
        return;
    }
    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    CHECK(dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    dq_mln_arm9 cpu;
    CHECK(dq_mln_arm9_cpu(&state, &cpu, &err));
    CHECK_EQ_INT(cpu.cycles, 1234567u);
    CHECK_EQ_INT(cpu.halted, 0u);
    /* R15 sits at section data + 8 + 15*4; the fixture put 0x100 + 15 there. */
    CHECK_EQ_INT(cpu.pc, 0x100u + 15u);
    CHECK_EQ_INT(cpu.regs[15], cpu.pc);
    for (unsigned r = 0; r < 16u; ++r) {
        CHECK_EQ_INT(cpu.regs[r], 0x100u + r);
    }
    CHECK_EQ_INT(cpu.regs[14], 0x100u + 14u); /* lr is the return site */
    /* melonDS stores the fetch pointer: the fixture is ARM mode, so the
     * executed instruction is R[15] - 4. */
    CHECK_EQ_INT(cpu.pc_exec, cpu.pc - 4u);
    CHECK_EQ_INT(cpu.cpsr, 0x8000001Fu);
    free(buf);
}

TEST_CASE(test_mln_main_ram_digest_matches_the_reference) {
    uint8_t *buf = build_fixture();
    CHECK(buf != NULL);
    if (buf == NULL) {
        return;
    }
    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    CHECK(dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    uint32_t digest = 0;
    CHECK(dq_mln_main_ram_digest(&state, &digest, &err));
    CHECK_EQ_INT(digest, EXPECTED_RAM_DIGEST);

    /* One changed byte changes the digest: it really covers the 16 MiB block. */
    const size_t ram_at = 16u + 16u + 4u + (size_t)DQ_MLN_MAIN_RAM_SIZE - 1u;
    buf[ram_at] ^= 0xFFu;
    CHECK(dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    uint32_t other = 0;
    CHECK(dq_mln_main_ram_digest(&state, &other, &err));
    CHECK(other != digest);
    free(buf);
}

TEST_CASE(test_mln_exposes_the_main_ram_block_it_digests) {
    uint8_t *buf = build_fixture();
    CHECK(buf != NULL);
    if (buf == NULL) {
        return;
    }
    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    CHECK(dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    const uint8_t *ram = NULL;
    uint32_t size = 0;
    CHECK(dq_mln_main_ram(&state, &ram, &size, &err));
    CHECK_EQ_INT(size, DQ_MLN_MAIN_RAM_SIZE);
    CHECK(ram == buf + 16u + 16u + 4u); /* "NDSG" + 16 + the u32 config */
    /* The block handed out is the block the digest covers. */
    uint32_t digest = 0;
    CHECK(dq_mln_main_ram_digest(&state, &digest, &err));
    CHECK_EQ_INT(digest, EXPECTED_RAM_DIGEST);
    CHECK_EQ_INT(dq_fnv1a(ram, size), digest);
    free(buf);
}

/* A state whose "NDSG" section runs as far as IF2, so the IME/IE/IF reader has
 * the fields NDS::DoSavestate writes: config, MainRAM, SharedWRAM, ARM7WRAM,
 * ExMemCnt, ROMSeed0/1, WifiWaitCnt, IME[2], IE[2], IF[2], IE2, IF2. */
#define IRQ_IME_AT (4u + 0x1000000u + 0x8000u + 0x10000u + 4u + 16u + 16u + 2u)
#define IRQ_DATA (IRQ_IME_AT + 8u + 8u + 8u + 4u + 4u)

TEST_CASE(test_mln_reads_the_arm9_interrupt_registers) {
    const size_t total = 16u + 16u + IRQ_DATA;
    uint8_t *buf = (uint8_t *)calloc(1, total);
    CHECK(buf != NULL);
    if (buf == NULL) {
        return;
    }
    memcpy(buf, "MELN", 4u);
    put16(buf + 4u, DQ_MLN_MAJOR);
    put16(buf + 6u, DQ_MLN_MINOR);
    put32(buf + 8u, (uint32_t)total);
    memcpy(buf + 16u, "NDSG", 4u);
    put32(buf + 20u, (uint32_t)(16u + IRQ_DATA));
    uint8_t *data = buf + 32u;
    put32(data + 0u, 0x00000001u); /* config */
    put32(data + IRQ_IME_AT + 0u, 0x00000001u); /* IME[0] ARM9 */
    put32(data + IRQ_IME_AT + 8u, 0x00040F1Du); /* IE[0] */
    put32(data + IRQ_IME_AT + 16u, 0x00080000u); /* IF[0] */

    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    CHECK(dq_mln_parse(buf, total, &state, &err));
    dq_mln_irq irq;
    CHECK(dq_mln_nds_irq(&state, &irq, &err));
    CHECK_EQ_INT(irq.ime, 0x00000001u);
    CHECK_EQ_INT(irq.ie, 0x00040F1Du);
    CHECK_EQ_INT(irq.iflags, 0x00080000u);
    /* IE & IF is empty here: the state's own pair asks for nothing. */
    CHECK_EQ_INT(irq.ie & irq.iflags, 0u);

    /* A section that ends before IF2 is refused by name, not read short. */
    put32(buf + 20u, (uint32_t)(16u + IRQ_IME_AT));
    put32(buf + 8u, (uint32_t)(16u + 16u + IRQ_IME_AT));
    CHECK(dq_mln_parse(buf, 16u + 16u + IRQ_IME_AT, &state, &err));
    CHECK(!dq_mln_nds_irq(&state, &irq, &err));
    CHECK_EQ_STR(dq_mln_error_name(err), "section");
    free(buf);
}

TEST_CASE(test_mln_rejects_states_it_cannot_read) {
    uint8_t *buf = build_fixture();
    CHECK(buf != NULL);
    if (buf == NULL) {
        return;
    }
    dq_mln state;
    dq_mln_error err = DQ_MLN_OK;

    CHECK(!dq_mln_parse(buf, 8u, &state, &err));
    CHECK_EQ_STR(dq_mln_error_name(err), "short");

    memcpy(buf, "MELX", 4u);
    CHECK(!dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    CHECK_EQ_STR(dq_mln_error_name(err), "magic");
    memcpy(buf, "MELN", 4u);

    put16(buf + 4, 12u);
    CHECK(!dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    CHECK_EQ_STR(dq_mln_error_name(err), "version");
    put16(buf + 4, DQ_MLN_MAJOR);
    put16(buf + 6, 1u); /* from the future */
    CHECK(!dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    CHECK_EQ_STR(dq_mln_error_name(err), "version");
    put16(buf + 6, DQ_MLN_MINOR);

    put32(buf + 8, FIXTURE_TOTAL - 1u);
    CHECK(!dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    CHECK_EQ_STR(dq_mln_error_name(err), "length");
    put32(buf + 8, FIXTURE_TOTAL);

    /* A section that claims to run past the buffer. */
    put32(buf + 16u + 4u, NDSG_TOTAL + 0x1000u);
    CHECK(!dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    CHECK_EQ_STR(dq_mln_error_name(err), "range");
    /* Shrinking a section leaves the rest of the file where a section header no
     * longer is, so the table walk itself fails: still a named refusal. */
    put32(buf + 16u + 4u, NDSG_TOTAL / 2u);
    CHECK(!dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    CHECK_EQ_STR(dq_mln_error_name(err), "range");
    put32(buf + 16u + 4u, NDSG_TOTAL);

    /* A missing ARM9 section is named, not zero-filled. */
    put32(buf + 16u + 4u, NDSG_TOTAL + ARM9_TOTAL);
    CHECK(dq_mln_parse(buf, FIXTURE_TOTAL, &state, &err));
    {
        dq_mln_arm9 cpu;
        CHECK(!dq_mln_arm9_cpu(&state, &cpu, &err));
        CHECK_EQ_STR(dq_mln_error_name(err), "missing");
    }
    free(buf);
}

void test_mln_state_all(void) {
    test_mln_reads_header_and_sections();
    test_mln_reads_the_arm9_registers();
    test_mln_main_ram_digest_matches_the_reference();
    test_mln_exposes_the_main_ram_block_it_digests();
    test_mln_reads_the_arm9_interrupt_registers();
    test_mln_rejects_states_it_cannot_read();
}
