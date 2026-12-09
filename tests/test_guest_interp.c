#include "harness.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "dqix3ds/guest_interp.h"

/* A 4 KiB guest RAM at the DS main-RAM base: enough for the fixtures below
 * and small enough that a bug cannot hide in a large window. */
#define BASE 0x02000000u
#define RAM_WORDS 0x400u

static uint32_t s_ram[RAM_WORDS];
static dq_bus s_bus;
static dq_guest_cpu s_cpu;
static dq_interp s_interp;

static void emit(uint32_t offset, uint32_t insn) {
    CHECK(dq_bus_write32(&s_bus, BASE + offset, insn));
}

static void setup(void) {
    memset(s_ram, 0, sizeof s_ram);
    CHECK(dq_bus_init(&s_bus, s_ram, sizeof s_ram, BASE));
    CHECK(dq_cpu_init(&s_cpu));
    s_cpu.r[15] = BASE;
    CHECK(dq_interp_init(&s_interp, &s_cpu, &s_bus));
    s_interp.stop_pc = BASE + sizeof s_ram;
}

static void copy_cpu(dq_guest_cpu *out) {
    memset(out, 0, sizeof *out);
    memcpy(out->r, s_cpu.r, sizeof out->r);
    out->cpsr = s_cpu.cpsr;
}

static bool same_cpu(const dq_guest_cpu *a, const dq_guest_cpu *b) {
    return memcmp(a, b, sizeof *a) == 0;
}

TEST_CASE(test_interp_default_off) {
    CHECK(!dq_interp_default_enabled());
    /* A NULL CPU or bus is refused, not interpreted. */
    CHECK(!dq_interp_init(NULL, &s_cpu, &s_bus));
    CHECK(!dq_interp_init(&s_interp, NULL, &s_bus));
    CHECK(!dq_interp_init(&s_interp, &s_cpu, NULL));
    /* An uninitialized CPU (mode 0) has no usable bank. */
    dq_guest_cpu zeroed;
    memset(&zeroed, 0, sizeof zeroed);
    CHECK(!dq_interp_init(&s_interp, &zeroed, &s_bus));
}

TEST_CASE(test_interp_data_processing_immediate) {
    setup();
    /* MOV r0,#5; ADD r1,r0,#3; SUBS r2,r1,#8; CMP r1,#8; TST r1,#1 */
    emit(0, 0xE3A00005u);
    emit(4, 0xE2801003u);
    emit(8, 0xE2512008u);
    emit(12, 0xE3510008u);
    emit(16, 0xE3110001u);

    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], 5);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[1], 8);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    /* 8 - 8 = 0: Z set, C set (no borrow), N and V clear. */
    CHECK_EQ_INT(s_cpu.r[2], 0);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) == 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_V_BIT) == 0u);
    /* CMP r1,#8 sets Z and writes no register. */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);
    /* TST r1,#1 (8 & 1 == 0) sets Z; with no rotate the immediate
     * shifter leaves C as the previous instruction set it (still 1). */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK_EQ_INT(s_interp.executed, 5);

    /* 3 - 8 borrows: N set, C clear. */
    setup();
    emit(0, 0xE3A00003u); /* MOV r0,#3 */
    emit(4, 0xE2501008u); /* SUBS r1,r0,#8 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[1], 0xFFFFFFFBu);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) == 0u);

    /* Refusals: a comparison or test with S = 0 or a nonzero Rd, and
     * MOV/MVN with a nonzero Rn, are UNPREDICTABLE forms of the subset. */
    const struct {
        uint32_t insn;
        const char *detail;
    } refused[] = {
        {0xE3400005u, "data-processing-opcode"}, /* CMP r0,#5 without S */
        {0xE3501005u, "data-processing-opcode"}, /* CMP r0,#5, Rd=1 */
        {0xE3A10005u, "data-processing-opcode"}, /* MOV r1,#5, Rn=1 */
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0, refused[i].insn);
        dq_guest_cpu before;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
    }
}

TEST_CASE(test_interp_data_processing_arithmetic) {
    setup();
    /* 0: MOV r0,#3; 4: RSBS r1,r0,#8 (8-3=5, no borrow, C=1);
     * 8: MOV r2,#0; 12: SUBS r2,r2,#1 (0-1 borrows, C=0, N=1);
     * 16: ADDS r3,r2,#1 (0xFFFFFFFF+1=0, C=1, Z=1);
     * 20: ADC r4,r2,#1 (0xFFFFFFFF+1+C=1, C in); 24: SBCS r5,r2,#1
     * (0xFFFFFFFF-1+C, C=1, N=1); 28: MOV r6,#2;
     * 32: RSCS r7,r6,#5 (5-2-1+C=3, C=1). */
    emit(0, 0xE3A00003u);
    emit(4, 0xE2701008u);
    emit(8, 0xE3A02000u);
    emit(12, 0xE2522001u);
    emit(16, 0xE2923001u);
    emit(20, 0xE2A24001u);
    emit(24, 0xE2D25001u);
    emit(28, 0xE3A06002u);
    emit(32, 0xE2F67005u);

    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* RSBS */
    CHECK_EQ_INT(s_cpu.r[1], 5u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) == 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* MOV r2,#0 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* SUBS */
    CHECK_EQ_INT(s_cpu.r[2], 0xFFFFFFFFu);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) == 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* ADDS */
    CHECK_EQ_INT(s_cpu.r[3], 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) == 0u);
    /* ADC reads the incoming C (1) and leaves the flags alone. */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[4], 1u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    /* SBCS: 0xFFFFFFFF - 1 with C = 1 borrows nothing, so C stays 1. */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[5], 0xFFFFFFFEu);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* MOV r6,#2 */
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) != 0u); /* no S: untouched */
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* RSCS */
    CHECK_EQ_INT(s_cpu.r[7], 3u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) == 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);
    CHECK_EQ_INT(s_interp.executed, 9);

    /* An S-bit arithmetic form writes the flags and the non-S form does not. */
    setup();
    emit(0, 0xE3A0000Fu); /* MOV r0,#15 */
    emit(4, 0xE2901001u); /* ADDS r1,r0,#1 -> 16, no carry */
    emit(8, 0xE2A02001u); /* ADC r2,r0,#1 -> 16 + C = 16, flags keep */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[1], 16u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) == 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[2], 16u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);
}

TEST_CASE(test_interp_data_processing_bitwise) {
    setup();
    /* 0: MOV r0,#0xF0; 4: BIC r1,r0,#0x30 -> 0xC0; 8: MVN r2,#0xF0;
     * 12: CMP r0,#0 -> C=1; 16: MVNS r3,r0 -> ~0xF0, N=1, C keeps 1;
     * 20: MOV r4,#0xFF; 24: MOV r6,#0x18; 28: BIC r5,r0,r6 -> 0xE0;
     * 32: TEQ r4,#0xFF -> Z=1; 36: CMN r4,#1 -> 0x100, C=0;
     * 40: CMP r4,#0xFF -> 0, Z=1, C=1. */
    emit(0, 0xE3A000F0u);
    emit(4, 0xE3C01030u);
    emit(8, 0xE3E020F0u);
    emit(12, 0xE3500000u);
    emit(16, 0xE1F03000u);
    emit(20, 0xE3A040FFu);
    emit(24, 0xE3A06018u);
    emit(28, 0xE1C05006u);
    emit(32, 0xE33400FFu);
    emit(36, 0xE3740001u);
    emit(40, 0xE35400FFu);

    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* MOV */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* BIC */
    CHECK_EQ_INT(s_cpu.r[1], 0xC0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) == 0u); /* no S: untouched */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* MVN */
    CHECK_EQ_INT(s_cpu.r[2], 0xFFFFFF0Fu);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* CMP */
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* MVNS */
    CHECK_EQ_INT(s_cpu.r[3], 0xFFFFFF0Fu);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);
    /* LSL #0 leaves C as the previous CMP set it. */
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* MOV r4 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* MOV r6 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* BIC reg */
    CHECK_EQ_INT(s_cpu.r[5], 0xE0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u); /* no S: untouched */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* TEQ */
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) == 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* CMN */
    CHECK_EQ_INT(s_cpu.r[4], 0xFFu);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) == 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) == 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* CMP */
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) == 0u);
    CHECK_EQ_INT(s_interp.executed, 11);
}

TEST_CASE(test_interp_shifts_and_flags) {
    setup();
    /* MOV r0,#1; MOVS r1,r0,LSR #1; MOV r2,#0xFF,ROR #8 */
    emit(0, 0xE3A00001u);
    emit(4, 0xE1B010A0u);
    emit(8, 0xE3A024FFu);

    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    /* 1 >> 1 = 0: the shifted-out bit is the carry, so C=1 and Z=1. */
    CHECK_EQ_INT(s_cpu.r[1], 0);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    /* 0xFF ror 8 == 0xFF000000, and a MOV without S leaves the flags. */
    CHECK_EQ_INT(s_cpu.r[2], 0xFF000000u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);

    /* ASR of a negative value keeps its sign. */
    setup();
    emit(0, 0xE3A06000u); /* MOV r6,#0 */
    emit(4, 0xE2506008u); /* SUBS r6,r0,#8 -> -8 */
    emit(8, 0xE1B071C6u); /* MOVS r7,r6,ASR #3 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[6], 0xFFFFFFF8u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[7], 0xFFFFFFFFu);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) != 0u);
}

TEST_CASE(test_interp_register_shift) {
    /* MOV r0,#1; MOV r1,#32; MOVS r2,r0,LSL r1: 1 << 32 is 0 and C comes
     * from bit 0 of the value. */
    setup();
    emit(0, 0xE3A00001u);
    emit(4, 0xE3A01020u);
    emit(8, 0xE1B02110u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[2], 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);

    /* MOV r0,#0; SUBS r0,r0,#8; MOV r1,#33; MOVS r3,r0,ASR r1: -8 ASR 33
     * fills with the sign and takes C from bit 31. */
    setup();
    emit(0, 0xE3A00000u);
    emit(4, 0xE2500008u);
    emit(8, 0xE3A01021u);
    emit(12, 0xE1B03150u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[3], 0xFFFFFFFFu);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);

    /* MOV r0,#1; MOV r1,#32; MOVS r2,r0,ROR r1: a multiple of 32 keeps the
     * value and takes C from bit 31 (here 0). */
    setup();
    emit(0, 0xE3A00001u);
    emit(4, 0xE3A01020u);
    emit(8, 0xE1B02170u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[2], 1u);
    /* C comes from bit 31 of the unchanged value (here 0). */
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) == 0u);

    /* RRX: rotate right through the incoming carry. CMP r0,#1 leaves C set,
     * so r0 = 0x80000000 | (2 >> 1) and the shifted-out bit clears C. */
    setup();
    emit(0, 0xE3A00002u); /* MOV r0,#2 */
    emit(4, 0xE3500001u); /* CMP r0,#1 -> C=1 */
    emit(8, 0xE1B00060u); /* MOVS r0,r0,RRX */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) != 0u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], 0x80000001u);
    CHECK((s_cpu.cpsr & DQ_CPSR_C_BIT) == 0u);

    /* Rs = R15 is UNPREDICTABLE: refused before anything executes. */
    setup();
    emit(0, 0xE1A00F10u); /* MOV r0,r0,LSL r15 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_INT(s_interp.executed, 0);
    CHECK_EQ_INT(s_cpu.r[0], 0);
}

TEST_CASE(test_interp_branch_and_condition) {
    setup();
    /* 0: MOV r0,#5; 4: CMP r0,#5; 8: BNE +1 (not taken);
     * 12: BEQ +1 (taken, -> 24); 16: B +0 (skipped);
     * 20: BX lr (unreached); 24: BL +1 (r14=28, -> 36);
     * 28/32: skipped placeholders; 36: BX lr (-> 28, the stop PC). */
    emit(0, 0xE3A00005u);
    emit(4, 0xE3500005u);
    emit(8, 0x1A000001u);
    emit(12, 0x0A000001u);
    emit(16, 0xEA000000u);
    emit(20, 0xE12FFF1Eu);
    emit(24, 0xEB000001u);
    emit(36, 0xE12FFF1Eu);

    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    /* Z=1, so BNE is skipped but still counted as executed. */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 12u);
    /* BEQ is taken: target = pc + 8 + (1 << 2) = BASE + 24. */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 24u);
    /* BL links pc + 4 and goes to pc + 8 + 4 = BASE + 36. */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[14], BASE + 28u);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 36u);
    /* BX LR returns; with that PC as the stop PC the run ends there. */
    s_interp.stop_pc = BASE + 28u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_run(&s_interp, 4), DQ_INTERP_STOP);
}

TEST_CASE(test_interp_load_store) {
    setup();
    /* 0: MOV r0,#0x02000000 (2 ror 8); 4: MOV r1,#0x5A;
     * 8: STR r1,[r0,#4]; 12: LDR r2,[r0,#4]; 16: STRB r1,[r0,#1];
     * 20: LDRB r3,[r0,#1]; 24: LDR r4,[pc,#0] -> the word at BASE+32. */
    emit(0, 0xE3A00402u);
    emit(4, 0xE3A0105Au);
    emit(8, 0xE5801004u);
    emit(12, 0xE5902004u);
    emit(16, 0xE5C01001u);
    emit(20, 0xE5D03001u);
    emit(24, 0xE59F4000u);
    CHECK(dq_bus_write32(&s_bus, BASE + 32u, 0xC0FFEE00u));

    s_interp.stop_pc = BASE + 28u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 32), DQ_INTERP_STOP);
    CHECK_EQ_INT(s_interp.executed, 7);
    CHECK_EQ_INT(s_cpu.r[2], 0x5Au);
    CHECK_EQ_INT(s_cpu.r[3], 0x5Au);
    CHECK_EQ_INT(s_cpu.r[4], 0xC0FFEE00u);
    uint32_t word = 0;
    uint8_t byte = 0;
    CHECK(dq_bus_read32(&s_bus, BASE + 4u, &word));
    CHECK_EQ_INT(word, 0x5Au);
    CHECK(dq_bus_read8(&s_bus, BASE + 1u, &byte));
    CHECK_EQ_INT(byte, 0x5Au);

    /* Post-indexed: 0x800: MOV r0,#0x02000000; 0x804: MOV r1,#0x5A;
     * 0x808: STR r1,[r0],#8; 0x80C: LDR r2,[r0],#4;
     * 0x810: STRB r1,[r0],#-4; 0x814: LDRB r3,[r0],#1;
     * 0x818: MOV r0,#0x02000000; 0x81C: LDR r0,[r0],#4 (base = Rd). */
    setup();
    emit(0x800u, 0xE3A00402u);
    emit(0x804u, 0xE3A0105Au);
    emit(0x808u, 0xE4801008u);
    emit(0x80Cu, 0xE4902004u);
    emit(0x810u, 0xE4401004u);
    emit(0x814u, 0xE4D03001u);
    emit(0x818u, 0xE3A00402u);
    emit(0x81Cu, 0xE4900004u);
    CHECK(dq_bus_write32(&s_bus, BASE + 8u, 0xDEADBEEFu));
    s_cpu.r[15] = BASE + 0x800u;

    s_interp.stop_pc = BASE + 0x820u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 32), DQ_INTERP_STOP);
    CHECK_EQ_INT(s_interp.executed, 8);
    CHECK_EQ_INT(s_cpu.r[2], 0xDEADBEEFu);
    /* STRB r1,[r0],#-4 stored 0x5A at BASE+12 and moved the base back to
     * BASE+8, so the byte load below reads BASE+8's low byte. */
    CHECK_EQ_INT(s_cpu.r[3], 0xEFu);
    /* A load into the base register keeps the loaded value: the word at
     * BASE (the 0x5A stored first), not the written-back base. */
    CHECK_EQ_INT(s_cpu.r[0], 0x5Au);
    CHECK(dq_bus_read32(&s_bus, BASE, &word));
    CHECK_EQ_INT(word, 0x5Au);
    CHECK(dq_bus_read8(&s_bus, BASE + 12u, &byte));
    CHECK_EQ_INT(byte, 0x5Au);

    /* Register offset (verified encodings): 0x900: MOV r0,#0x02000000;
     * 0x904: MOV r1,#1; 0x908: STR r1,[r0,r1,LSL #2] -> 1 at BASE+4;
     * 0x90C: LDR r2,[r0,r1,LSL #2]; 0x910: LDR r3,[r0,r1,LSL #2]!
     * -> r0 written back to BASE+4; 0x914: LDR r4,[r0],r1 -> post-indexed,
     * base + 1 after the transfer. */
    setup();
    emit(0x900u, 0xE3A00402u);
    emit(0x904u, 0xE3A01001u);
    emit(0x908u, 0xE7801101u);
    emit(0x90Cu, 0xE7902101u);
    emit(0x910u, 0xE7B03101u);
    emit(0x914u, 0xE6904001u);
    s_cpu.r[15] = BASE + 0x900u;

    s_interp.stop_pc = BASE + 0x918u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 32), DQ_INTERP_STOP);
    CHECK_EQ_INT(s_interp.executed, 6);
    CHECK_EQ_INT(s_cpu.r[2], 1u);
    CHECK_EQ_INT(s_cpu.r[3], 1u);
    CHECK_EQ_INT(s_cpu.r[4], 1u);
    CHECK_EQ_INT(s_cpu.r[1], 1u);
    /* The pre-indexed writeback moved the base to BASE+4, and the
     * post-indexed load then moved it by the offset register (1). */
    CHECK_EQ_INT(s_cpu.r[0], BASE + 5u);
    CHECK(dq_bus_read32(&s_bus, BASE + 4u, &word));
    CHECK_EQ_INT(word, 1u);

    /* The reset path's own form: STRB r12,[r5,r8] with a zero shift. */
    setup();
    emit(0x900u, 0xE7C5C008u);
    s_cpu.r[15] = BASE + 0x900u;
    s_cpu.r[5] = BASE + 0x100u;
    s_cpu.r[8] = 0x11u;
    s_cpu.r[12] = 0x5Au;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK(dq_bus_read8(&s_bus, BASE + 0x111u, &byte));
    CHECK_EQ_INT(byte, 0x5Au);
    CHECK_EQ_INT(s_cpu.r[5], BASE + 0x100u);

    /* Pre-indexed immediate writeback (M2 G6): `str r2,[r1,#4]!` stores at
     * BASE+4 and leaves the base there, and `ldrb r3,[r4,#-1]!` is the reset
     * path's own form at 0x0200099C. */
    setup();
    emit(0x820u, 0xE5A12004u);
    s_cpu.r[15] = BASE + 0x820u;
    s_cpu.r[1] = BASE + 0x200u;
    s_cpu.r[2] = 0x5Au;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[1], BASE + 0x204u);
    CHECK(dq_bus_read32(&s_bus, BASE + 0x204u, &word));
    CHECK_EQ_INT(word, 0x5Au);

    setup();
    emit(0x830u, 0xE5735001u);
    s_cpu.r[15] = BASE + 0x830u;
    s_cpu.r[3] = BASE + 0x305u;
    CHECK(dq_bus_write8(&s_bus, BASE + 0x304u, 0x7Eu));
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[5], 0x7Eu);
    CHECK_EQ_INT(s_cpu.r[3], BASE + 0x304u);

    /* Refusals: the unprivileged LDRT/STRT form, a store whose data register
     * is the base it also writes back, and a load into the PC.
     * (forced user-mode access, which this CPU and bus cannot model) and a
     * load into the PC (a branch, not a load). */
    const struct {
        uint32_t insn;
        const char *detail;
    } refused[] = {
        {0xE1E110B2u, "load-store-writeback"},    /* STRH r1,[r1]! */
        {0xE4B15004u, "load-store-unprivileged"}, /* LDRT r5,[r1],#4 */
        {0xE490F004u, "pc"},                      /* LDR pc,[r0],#4 */
        {0xE79100C0u, "load-store-register-offset"}, /* ASR #1: media bits */
        {0xE6B15000u, "load-store-unprivileged"}, /* LDRT r5,[r1],r0 */
        {0xE7A11000u, "pc"},                      /* STR r1,[r1,r0]! */
        {0xE791000Fu, "pc"},                      /* LDR r0,[r1,r15] */
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0x800u, refused[i].insn);
        s_cpu.r[15] = BASE + 0x800u;
        s_cpu.r[1] = BASE;
        CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.fault_pc, BASE + 0x800u);
        CHECK_EQ_INT(s_interp.executed, 0);
    }

    /* A bus refusal mid-transfer leaves the base unwritten: no transfer
     * completed, so no writeback is guessed. */
    setup();
    emit(0x800u, 0xE4915004u); /* LDR r5,[r1],#4 */
    s_cpu.r[15] = BASE + 0x800u;
    s_cpu.r[1] = 0x03000000u; /* outside this bus's RAM */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_BUS);
    CHECK_EQ_INT(s_interp.fault_addr, 0x03000000u);
    CHECK_EQ_INT(s_interp.fault_width, 4u);
    CHECK_EQ_INT(s_interp.executed, 0);
    CHECK_EQ_INT(s_cpu.r[1], 0x03000000u);
}

TEST_CASE(test_interp_extra_load_store) {
    setup();
    /* The code lives at BASE+0x800 so the fixture's data at BASE cannot be
     * the instruction stream itself (this RAM is both).
     * 0x800: MOV r0,#0x02000000 (2 ror 8); 0x804: MOV r1,#0x5A;
     * 0x808: STRH r1,[r0,#2]; 0x80C: LDRH r2,[r0,#2];
     * 0x810: LDRSB r3,[r0,#2]; 0x814: LDRSH r4,[r0,#2];
     * 0x818: LDRH r5,[pc,#0] -> the halfword at BASE+0x820. */
    emit(0x800u, 0xE3A00402u);
    emit(0x804u, 0xE3A0105Au);
    emit(0x808u, 0xE1C010B2u);
    emit(0x80Cu, 0xE1D020B2u);
    emit(0x810u, 0xE1D030D2u);
    emit(0x814u, 0xE1D040F2u);
    emit(0x818u, 0xE1DF50B0u); /* LDRH r5,[pc,#0] (Rn=15) */
    CHECK(dq_bus_write16(&s_bus, BASE + 0x820u, 0xF00Du));
    s_cpu.r[15] = BASE + 0x800u;

    s_interp.stop_pc = BASE + 0x81Cu;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 32), DQ_INTERP_STOP);
    CHECK_EQ_INT(s_interp.executed, 7);
    uint16_t half = 0;
    CHECK(dq_bus_read16(&s_bus, BASE + 2u, &half));
    CHECK_EQ_INT(half, 0x5Au);
    /* Only the low halfword was written: the next one is untouched. */
    CHECK(dq_bus_read16(&s_bus, BASE + 4u, &half));
    CHECK_EQ_INT(half, 0u);
    CHECK_EQ_INT(s_cpu.r[2], 0x5Au);
    CHECK_EQ_INT(s_cpu.r[3], 0x5Au);
    CHECK_EQ_INT(s_cpu.r[4], 0x5Au);
    CHECK_EQ_INT(s_cpu.r[5], 0xF00Du);

    /* Signed loads extend the byte/halfword they read. */
    setup();
    /* 0x800: MOV r0,#0x02000000; 0x804: LDRSB r3,[r0,#2];
     * 0x808: LDRSH r4,[r0,#2]; 0x80C: LDRSH r5,[r0,#6]; */
    emit(0x800u, 0xE3A00402u);
    emit(0x804u, 0xE1D030D2u);
    emit(0x808u, 0xE1D040F2u);
    emit(0x80Cu, 0xE1D050F6u);
    s_cpu.r[15] = BASE + 0x800u;
    CHECK(dq_bus_write8(&s_bus, BASE + 2u, 0x85u));
    CHECK(dq_bus_write16(&s_bus, BASE + 6u, 0x8001u));
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[3], 0xFFFFFF85u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    /* The halfword at BASE+2 is 0x0085: LDRSH keeps it positive. */
    CHECK_EQ_INT(s_cpu.r[4], 0x85u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[5], 0xFFFF8001u);
    CHECK_EQ_INT(s_interp.executed, 4);

    /* A register offset executes: `LDRH r3,[r0,r12]` (0xE19030BC) is the
     * reset path's own instruction, and the base stays put. */
    setup();
    emit(0x800u, 0xE3A0C004u); /* MOV r12,#4 */
    emit(0x804u, 0xE19030BCu);  /* LDRH r3,[r0,r12] */
    s_cpu.r[15] = BASE + 0x800u;
    s_cpu.r[0] = BASE;
    CHECK(dq_bus_write16(&s_bus, BASE + 4u, 0xBEEFu));
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[3], 0xBEEFu);
    CHECK_EQ_INT(s_cpu.r[0], BASE);
    CHECK_EQ_INT(s_cpu.r[12], 4u);

    /* Register offset with writeback: the base becomes the offset address
     * (`LDRH r5,[r1,r2]!`), and a store with a register offset writes
     * `base + r2` (`STRH r1,[r0,r2]`). */
    setup();
    emit(0x800u, 0xE3A02004u); /* MOV r2,#4 (the offset) */
    emit(0x804u, 0xE3A0105Au); /* MOV r1,#0x5A (the value) */
    emit(0x808u, 0xE18010B2u); /* STRH r1,[r0,r2] */
    emit(0x80Cu, 0xE1B050B2u); /* LDRH r5,[r0,r2]! */
    s_cpu.r[15] = BASE + 0x800u;
    s_cpu.r[0] = BASE;
    for (int i = 0; i < 4; i++) {
        CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    }
    uint16_t reg_half = 0;
    CHECK(dq_bus_read16(&s_bus, BASE + 4u, &reg_half));
    CHECK_EQ_INT(reg_half, 0x5Au);
    CHECK_EQ_INT(s_cpu.r[5], 0x5Au);
    CHECK_EQ_INT(s_cpu.r[0], BASE + 4u);

    /* Post-indexed extra load/store (CTR-147): the transfer is at the base
     * and the base is written back afterwards, so `strh r1,[r0],#2` stores
     * at the base and leaves r0 at `base + 2`, a negative post-index goes
     * back, and a load into the base keeps the loaded value.
     * 0x800: MOV r1,#0x5A; 0x804: STRH r1,[r0],#2;
     * 0x808: LDRH r2,[r0],#-2; 0x80C: LDRSH r3,[r0],#2;
     * 0x810: LDRH r0,[r0],#-2 (load into the base). */
    setup();
    emit(0x800u, 0xE3A0105Au);
    emit(0x804u, 0xE0C010B2u);
    emit(0x808u, 0xE05020B2u);
    emit(0x80Cu, 0xE0D030F2u);
    emit(0x810u, 0xE05000B2u);
    CHECK(dq_bus_write16(&s_bus, BASE + 2u, 0x1234u));
    s_cpu.r[15] = BASE + 0x800u;
    s_cpu.r[0] = BASE;
    for (int i = 0; i < 5; i++) {
        CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    }
    uint16_t post_half = 0;
    CHECK(dq_bus_read16(&s_bus, BASE, &post_half));
    CHECK_EQ_INT(post_half, 0x005Au);
    /* The negative post-index loaded the halfword at base+2. */
    CHECK_EQ_INT(s_cpu.r[2], 0x1234u);
    CHECK_EQ_INT(s_cpu.r[3], 0x5Au);
    /* A load into the base keeps the loaded value and skips the writeback. */
    CHECK_EQ_INT(s_cpu.r[0], 0x1234u);

    /* Refusals leave the CPU and memory untouched and are named. */
    const struct {
        uint32_t insn;
        uint32_t rn_value;
        const char *detail;
    } refused[] = {
        {0xE1D050B1u, BASE, "unaligned"}, /* LDRH r5,[r0,#1] */
        {0xE1B000B0u, BASE,
         "extra-load-store-register-offset"}, /* LDRH ...! into the base */
        {0xE19050BFu, BASE, "pc"},          /* LDRH r5,[r0,r15] */
        {0xE1C11090u, BASE, "extra-load-store"}, /* op=00 */
        {0xE1E000B2u, BASE, "load-store-writeback"}, /* STRH into the base ! */
        {0xE0E100B2u, BASE, "load-store-unprivileged"}, /* STRHT post */
        {0xE09100B1u, BASE, "load-store-post-index"}, /* LDRH r0,[r1],r1 */
        {0xE1D0F0B0u, BASE, "pc"}, /* LDRH r15 */
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0x800u, refused[i].insn);
        s_cpu.r[15] = BASE + 0x800u;
        s_cpu.r[0] = refused[i].rn_value;
        dq_guest_cpu before;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.fault_pc, BASE + 0x800u);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
        uint16_t stored = 0;
        CHECK(dq_bus_read16(&s_bus, BASE, &stored));
        CHECK_EQ_INT(stored, 0u);
    }

    /* A refused halfword transfer names the access with width 2. */
    setup();
    emit(0x800u, 0xE1D050B0u); /* LDRH r5,[r0] */
    s_cpu.r[15] = BASE + 0x800u;
    s_cpu.r[0] = 0x03000000u; /* outside this bus's RAM */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_BUS);
    CHECK_EQ_INT(s_interp.fault_addr, 0x03000000u);
    CHECK_EQ_INT(s_interp.fault_width, 2u);
    CHECK(!s_interp.fault_write);
    CHECK_EQ_INT(s_interp.executed, 0);
}

/* The dual transfers (LDRD/STRD) live in the extra load/store space and
 * share bits 7-4 with LDRSB/LDRSH: 1101 is a load and 1111 a store, and L
 * (bit 20) clear is the only difference, so the halfword path would have
 * read an LDRD as a byte store. Each encoding below was disassembled with
 * the project toolchain before it was used here. */
TEST_CASE(test_interp_dual_load_store) {
    setup();
    /* LDRD r2,[r1,#4] (0xE1C120D4) loads the pair at BASE+0x104/+0x108
     * and leaves the base alone; STRD r4,[r1] (0xE1C140F0) stores the
     * pair at BASE+0x100; LDRD r2,[r1,#-8]! (0xE16120D8) loads and
     * writes the base back. */
    const uint32_t data = BASE + 0x100u;
    CHECK(dq_bus_write32(&s_bus, data + 4u, 0x11111111u));
    CHECK(dq_bus_write32(&s_bus, data + 8u, 0x22222222u));
    CHECK(dq_bus_write32(&s_bus, data - 8u, 0x33333333u));
    CHECK(dq_bus_write32(&s_bus, data - 4u, 0x44444444u));
    s_cpu.r[1] = data;
    emit(0x800u, 0xE1C120D4u); /* LDRD r2,[r1,#4] */
    s_cpu.r[15] = BASE + 0x800u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[2], 0x11111111u);
    CHECK_EQ_INT(s_cpu.r[3], 0x22222222u);
    CHECK_EQ_INT(s_cpu.r[1], data); /* no writeback */
    CHECK_EQ_INT(s_cpu.r[15], BASE + 0x804u);

    emit(0x804u, 0xE1C140F0u); /* STRD r4,[r1] */
    s_cpu.r[4] = 0xCAFEBABEu;
    s_cpu.r[5] = 0x0BADC0DEu;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    uint32_t word = 0;
    CHECK(dq_bus_read32(&s_bus, data, &word));
    CHECK_EQ_INT(word, 0xCAFEBABEu);
    CHECK(dq_bus_read32(&s_bus, data + 4u, &word));
    CHECK_EQ_INT(word, 0x0BADC0DEu);
    CHECK_EQ_INT(s_cpu.r[1], data);

    emit(0x808u, 0xE16120D8u); /* LDRD r2,[r1,#-8]! */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[2], 0x33333333u);
    CHECK_EQ_INT(s_cpu.r[3], 0x44444444u);
    CHECK_EQ_INT(s_cpu.r[1], data - 8u);
    CHECK_EQ_INT(s_interp.executed, 3);

    /* A PC base loads from pc + 8 + 4 without a writeback. */
    setup();
    emit(0x800u, 0xE1CF20D4u); /* LDRD r2,[pc,#4] -> at BASE+0x80C */
    CHECK(dq_bus_write32(&s_bus, BASE + 0x80Cu, 0x5A5A5A5Au));
    CHECK(dq_bus_write32(&s_bus, BASE + 0x810u, 0xA5A5A5A5u));
    s_cpu.r[15] = BASE + 0x800u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[2], 0x5A5A5A5Au);
    CHECK_EQ_INT(s_cpu.r[3], 0xA5A5A5A5u);

    /* A bus refusal on the first word changes nothing, so the pair is not
     * half-loaded and the base is not written. */
    setup();
    s_cpu.r[1] = BASE;
    s_cpu.r[2] = 0xDEADBEEFu;
    s_cpu.r[3] = 0xFEEDFACEu;
    emit(0x800u, 0xE14120D8u); /* LDRD r2,[r1,#-8] -> below this RAM */
    s_cpu.r[15] = BASE + 0x800u;
    dq_guest_cpu before;
    copy_cpu(&before);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_BUS);
    CHECK_EQ_INT(s_interp.fault_addr, BASE - 8u);
    CHECK_EQ_INT(s_interp.fault_width, 4u);
    CHECK(!s_interp.fault_write);
    CHECK_EQ_INT(s_interp.executed, 0);
    CHECK(same_cpu(&before, &s_cpu));

    /* The forms this class cannot take are refused by name with no state
     * change: an odd pair, an unaligned address, a writeback into the
     * pair, P=0 with W=1, the register-offset form, a pair ending in the
     * PC and a PC base with a writeback. */
    const struct {
        uint32_t insn;
        const char *detail;
    } refused[] = {
        {0xE1C110D4u, "extra-load-store"}, /* LDRD r1,[r1,#4] (odd Rd) */
        {0xE1C120D2u, "unaligned"},         /* LDRD r2,[r1,#2] */
        {0xE1E220D4u, "extra-load-store"},  /* LDRD r2,[r2,#4]! */
        {0xE0E120D4u, "extra-load-store"},  /* LDRD r2,[r1],#4 (P=0,W=1) */
        {0xE18120D4u, "extra-load-store-register-offset"},
        {0xE1C1F0D4u, "pc"},                /* LDRD pc,[r1,#4] */
        {0xE1C1E0D4u, "pc"},                /* LDRD lr,[r1,#4] */
        {0xE1EF20D4u, "pc"},                /* LDRD r2,[pc,#4]! */
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0x800u, refused[i].insn);
        s_cpu.r[1] = BASE + 0x100u;
        s_cpu.r[15] = BASE + 0x800u;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp),
                     DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
    }
}

/* LDM with the PC in its list is the game's function return (CTR-143): the
 * PC is loaded last, the base is written back before the branch, and an odd
 * loaded value (which would switch state) is UNPREDICTABLE and refused. */
TEST_CASE(test_interp_ldm_pc_return) {
    /* The reset path's own return: LDMIA r13!,{r4,pc}. Registers are
     * loaded lowest-first, so [r13] is r4 and [r13+4] is the return
     * address. */
    setup();
    CHECK(dq_bus_write32(&s_bus, BASE + 0x100u, 0x55u));
    CHECK(dq_bus_write32(&s_bus, BASE + 0x104u, 0x02000100u));
    emit(0, 0xE8BD8010u);
    s_cpu.r[13] = BASE + 0x100u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_interp.executed, 1);
    CHECK_EQ_INT(s_cpu.r[4], 0x55u);
    /* The base is written back before the branch (the PC is not `+4`). */
    CHECK_EQ_INT(s_cpu.r[13], BASE + 0x108u);
    CHECK_EQ_INT(s_cpu.r[15], 0x02000100u);

    /* The writeback happens before the branch. The data lives above the
     * code, which stays at the base of the window. */
    setup();
    CHECK(dq_bus_write32(&s_bus, BASE + 0x200u, 7u));
    CHECK(dq_bus_write32(&s_bus, BASE + 0x204u, 0x02000200u));
    emit(0, 0xE8B08002u); /* LDMIA r0!,{r1,pc} */
    s_cpu.r[0] = BASE + 0x200u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[1], 7u);
    CHECK_EQ_INT(s_cpu.r[0], BASE + 0x208u);
    CHECK_EQ_INT(s_cpu.r[15], 0x02000200u);

    /* An odd loaded value is UNPREDICTABLE on ARMv5: refused as `pc`, with
     * the PC and the base unchanged (no writeback). */
    setup();
    CHECK(dq_bus_write32(&s_bus, BASE + 0x200u, 0x02000001u));
    emit(0, 0xE8B08000u); /* LDMIA r0!,{pc} */
    s_cpu.r[0] = BASE + 0x200u;
    dq_guest_cpu before;
    copy_cpu(&before);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(s_interp.detail, "pc");
    CHECK_EQ_INT(s_interp.executed, 0);
    CHECK(same_cpu(&before, &s_cpu));

    /* An STM that writes the PC and an LDM that loads it with S set (a CPSR
     * restore) stay outside the subset, by name. */
    const struct {
        uint32_t insn;
        const char *detail;
    } refused[] = {
        {0xE8808000u, "pc"}, /* STMIA r0,{pc} */
        /* `LDMIA r0,{pc}^` is now the exception return (CTR-286), so it is no
         * longer in this list; its own case is covered below. */
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0, refused[i].insn);
        s_cpu.r[0] = BASE;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp),
                     DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
    }
}

TEST_CASE(test_interp_bx_blx_exchange_state) {
    /* BX and BLX (register) share bits 27-20 with MSR, so neither may be
     * decoded as a PSR transfer. Both take the next state from bit 0 of the
     * target, as ARMv5 defines them; the reset path's own BLX (0xE12FFF30)
     * targets an even address, so it stays in ARM state. The exchange does
     * not make Thumb code executable: a target with bit 0 set enters the
     * Thumb state, which the next step refuses by name (`thumb-mode`, not
     * `thumb`). */
    setup();
    emit(0, 0xE12FFF30u); /* BLX r0 */
    s_cpu.r[0] = BASE + 0x100u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 0x100u);
    CHECK_EQ_INT(s_cpu.r[14], BASE + 4u);
    CHECK_EQ_INT(s_cpu.cpsr & DQ_CPSR_T_BIT, 0);

    setup();
    emit(0, 0xE12FFF10u); /* BX r0 */
    s_cpu.r[0] = BASE + 0x100u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 0x100u);
    CHECK_EQ_INT(s_cpu.cpsr & DQ_CPSR_T_BIT, 0);

    /* Bit 0 set: the state switches and the PC clears bit 0. Thumb is
     * decoded since CTR-284, so the next step executes the halfword there
     * (0x0000 is `mov r0,#0`) instead of refusing it. */
    setup();
    emit(0, 0xE12FFF10u); /* BX r0 */
    s_cpu.r[0] = BASE + 0x101u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 0x100u);
    CHECK(s_cpu.cpsr & DQ_CPSR_T_BIT);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 0x102u);
    CHECK_EQ_INT(s_cpu.r[0], BASE + 0x101u); /* 0x0000 is `lsl r0,r0,#0` */
    CHECK_EQ_INT(s_interp.executed, 2);

    /* An unaligned ARM target is UNPREDICTABLE: refused as `pc` before
     * LR, the PC or the state changes. */
    setup();
    emit(0, 0xE12FFF30u); /* BLX r0 */
    s_cpu.r[0] = BASE + 0x102u;
    dq_guest_cpu before;
    copy_cpu(&before);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(s_interp.detail, "pc");
    CHECK_EQ_INT(s_interp.fault_pc, BASE);
    CHECK_EQ_INT(s_interp.executed, 0);
    CHECK(same_cpu(&before, &s_cpu));
}

TEST_CASE(test_interp_coprocessor_app_path) {
    /* The app registers no CP15 resolver and no write handler, so both
     * coprocessor directions refuse identically: "coprocessor", the
     * instruction's own `fault_pc` and nothing executed. These are the reset
     * path's control read (`mrc p15,0,r0,c1,c0,0`), its DTCM write
     * (`mcr p15,0,r0,c6,c0,0`) and a cache write (`mcr p15,0,r0,c7,c0,0`). */
    const uint32_t forms[] = {0xEE110F10u, 0xEE060F10u, 0xEE070F10u};
    for (size_t i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        setup();
        emit(0, forms[i]);
        dq_guest_cpu before;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp),
                     DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, "coprocessor");
        CHECK_EQ_INT(s_interp.fault_pc, BASE);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
    }
}

TEST_CASE(test_interp_refusals_leave_state) {
    const struct {
        uint32_t insn;
        const char *detail;
    } refused[] = {
        {0xE0800192u, "multiply"},
        {0xE8900000u, "block-transfer"},
        {0xE120F000u, "psr"},
        {0xE1031092u, "swap"},
        {0xEE000000u, "coprocessor"},
        {0xEF00000Bu, "swi"},
        {0xE7F000F0u, "media"},
        {0xE1A05F10u, "register-shift"}, /* MOV r5,r0,LSL r15 */
        {0xE79100C0u, "load-store-register-offset"}, /* odd shift amount */
        {0xE4B15004u, "load-store-unprivileged"},
        {0xE1E110B2u, "load-store-writeback"},
        {0xE1C12090u, "extra-load-store"},
        {0xE3B0F000u, "psr"}, /* MOVS pc,#0: mode 0 has no SPSR bank */
        {0xF7F000F0u, "undefined"},
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0, refused[i].insn);
        dq_guest_cpu before;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp),
                     DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.fault_pc, BASE);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
    }

    /* A misaligned PC is still a refusal before any fetch. */
    setup();
    s_cpu.cpsr |= DQ_CPSR_T_BIT;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK); /* Thumb 0x0000 */
    CHECK_EQ_INT(s_cpu.r[15], BASE + 2u);
    setup();
    s_cpu.r[15] = BASE + 2u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(s_interp.detail, "pc");

    /* A bus that has no RAM at this address is a bus refusal, not a silent
     * zero: a second bus maps RAM elsewhere and cannot answer here. */
    static uint32_t other_ram[16];
    static dq_bus other_bus;
    static dq_interp other_interp;
    memset(other_ram, 0, sizeof other_ram);
    CHECK(dq_bus_init(&other_bus, other_ram, sizeof other_ram, 0x03000000u));
    s_cpu.r[15] = BASE;
    CHECK(dq_interp_init(&other_interp, &s_cpu, &other_bus));
    CHECK_EQ_INT(dq_interp_step(&other_interp), DQ_INTERP_FAULT_BUS);
    CHECK_EQ_STR(other_interp.detail, "bus");
    CHECK_EQ_INT(other_interp.executed, 0);
    /* A refused fetch names its own PC as a 4-byte read. */
    CHECK_EQ_INT(other_interp.fault_addr, BASE);
    CHECK_EQ_INT(other_interp.fault_width, 4u);
    CHECK(!other_interp.fault_write);

    /* A refused load/store names the access itself: address, width and
     * direction, never a guessed value. */
    setup();
    emit(0, 0xE5910000u); /* LDR r0,[r1] */
    s_cpu.r[1] = 0x03000000u; /* outside this bus's RAM */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_BUS);
    CHECK_EQ_INT(s_interp.fault_pc, BASE);
    CHECK_EQ_INT(s_interp.fault_addr, 0x03000000u);
    CHECK_EQ_INT(s_interp.fault_width, 4u);
    CHECK(!s_interp.fault_write);
    CHECK_EQ_INT(s_interp.executed, 0);

    setup();
    emit(0, 0xE5C12000u); /* STRB r2,[r1] */
    s_cpu.r[1] = 0x03000000u;
    s_cpu.r[2] = 0xA5u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_BUS);
    CHECK_EQ_INT(s_interp.fault_addr, 0x03000000u);
    CHECK_EQ_INT(s_interp.fault_width, 1u);
    CHECK(s_interp.fault_write);
    CHECK_EQ_INT(s_interp.executed, 0);
}

TEST_CASE(test_interp_run_to_stop_pc) {
    setup();
    /* 0: MOV r0,#0; 4: ADD r0,r0,#1; 8: CMP r0,#10; 12: BNE -4;
     * 16: BX lr */
    emit(0, 0xE3A00000u);
    emit(4, 0xE2800001u);
    emit(8, 0xE350000Au);
    emit(12, 0x1AFFFFFCu);
    emit(16, 0xE12FFF1Eu);
    s_interp.stop_pc = BASE + 20u;
    s_cpu.r[14] = BASE + 20u;

    CHECK_EQ_INT(dq_interp_run(&s_interp, 100), DQ_INTERP_STOP);
    /* 10 iterations of ADD/CMP plus 9 taken branches, the tenth branch
     * that falls through, the initial MOV and the final BX. */
    CHECK_EQ_INT(s_interp.executed, 32);
    CHECK_EQ_INT(s_interp.run_executed, 32);
    CHECK_EQ_INT(s_cpu.r[0], 10);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 20u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) != 0u);

    /* A budget that runs out first is reported as such, and budget 0 is a
     * refusal rather than a silent no-op. */
    setup();
    emit(0, 0xEAFFFFFEu); /* B -2: a one-instruction loop */
    s_interp.stop_pc = BASE + 0x100u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 7), DQ_INTERP_BUDGET);
    CHECK_EQ_INT(s_interp.executed, 7);
    /* The verdict carries the steps this run reached. */
    CHECK_EQ_INT(s_interp.run_executed, 7);
    CHECK_EQ_INT(dq_interp_run(&s_interp, 0), DQ_INTERP_BUDGET);
    CHECK_EQ_INT(s_interp.run_executed, 0);
    CHECK_EQ_INT(s_interp.executed, 7);

    /* A refusal's instruction was not executed: the count stops before it. */
    setup();
    emit(0, 0xE1A00000u); /* MOV r0,r0 */
    emit(4, 0xE1031092u); /* SWP r1,r2,[r3] */
    s_interp.stop_pc = BASE + 0x100u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 8), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_INT(s_interp.run_executed, 1);
    CHECK_EQ_INT(s_interp.executed, 1);

    /* A bank that stops returns STOP and never the budget, even with the
     * largest caller budget. */
    setup();
    emit(0, 0xE3A00001u); /* MOV r0,#1 */
    emit(4, 0xE2800001u); /* ADD r0,r0,#1 */
    emit(8, 0xE12FFF1Eu); /* BX lr */
    s_interp.stop_pc = BASE + 12u;
    s_cpu.r[14] = BASE + 12u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 0xFFFFFFFFu), DQ_INTERP_STOP);
    CHECK_EQ_INT(s_interp.run_executed, 3);
    CHECK_EQ_INT(s_cpu.r[0], 2);
}

TEST_CASE(test_interp_names_are_locked) {
    CHECK_EQ_STR(dq_interp_result_name(DQ_INTERP_OK), "ok");
    CHECK_EQ_STR(dq_interp_result_name(DQ_INTERP_STOP), "stop");
    CHECK_EQ_STR(dq_interp_result_name(DQ_INTERP_BUDGET), "budget");
    CHECK_EQ_STR(dq_interp_result_name(DQ_INTERP_FAULT_UNIMPLEMENTED),
                 "unimplemented");
    CHECK_EQ_STR(dq_interp_result_name(DQ_INTERP_FAULT_BUS), "bus");
    CHECK_EQ_INT(DQ_INTERP_CLASS_COUNT, 3);
    CHECK_EQ_STR(dq_interp_class_name(DQ_INTERP_CLASS_DATA_PROCESSING),
                 "data-processing");
    CHECK_EQ_STR(dq_interp_class_name(DQ_INTERP_CLASS_BRANCH), "branch");
    CHECK_EQ_STR(dq_interp_class_name(DQ_INTERP_CLASS_LOAD_STORE),
                 "load-store");
    CHECK_EQ_INT(DQ_INTERP_UNSUPPORTED_COUNT, 19);
    CHECK_EQ_STR(dq_interp_unsupported_name(
                     DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE),
                 "extra-load-store");
    CHECK_EQ_STR(dq_interp_unsupported_name(
                     DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE_REGISTER_OFFSET),
                 "extra-load-store-register-offset");
    CHECK_EQ_STR(dq_interp_unsupported_name(DQ_INTERP_UNSUPPORTED_UNALIGNED),
                 "unaligned");
    CHECK_EQ_STR(dq_interp_unsupported_name(DQ_INTERP_UNSUPPORTED_MULTIPLY),
                 "multiply");
    CHECK_EQ_STR(dq_interp_unsupported_name(DQ_INTERP_UNSUPPORTED_PC), "pc");
    CHECK_EQ_STR(dq_interp_unsupported_name(
                     DQ_INTERP_UNSUPPORTED_LOAD_STORE_POST_INDEX),
                 "load-store-post-index");
    CHECK_EQ_STR(dq_interp_unsupported_name(
                     DQ_INTERP_UNSUPPORTED_LOAD_STORE_UNPRIVILEGED),
                 "load-store-unprivileged");
}

TEST_CASE(test_interp_multiply) {
    setup();
    /* 0: MOV r0,#6; 4: MOV r1,#7; 8: MUL r2,r1,r0;
     * 12: MLA r3,r1,r0,r9; 16: UMULL r4,r5,r0,r1;
     * 20: UMLAL r4,r5,r0,r1; 24: SMULLS r6,r7,r8,r1 (r8 = -1). */
    emit(0, 0xE3A00006u);
    emit(4, 0xE3A01007u);
    emit(8, 0xE0020091u);
    emit(12, 0xE0239091u);
    emit(16, 0xE0845190u);
    emit(20, 0xE0A45190u);
    emit(24, 0xE0D67198u);
    s_cpu.r[8] = 0xFFFFFFFFu;

    s_interp.stop_pc = BASE + 28u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 32), DQ_INTERP_STOP);
    CHECK_EQ_INT(s_interp.executed, 7);
    CHECK_EQ_INT(s_cpu.r[2], 42u);
    CHECK_EQ_INT(s_cpu.r[3], 42u);
    CHECK_EQ_INT(s_cpu.r[5], 84u);
    CHECK_EQ_INT(s_cpu.r[4], 0u);
    /* -1 * 7 = -7: the high word is all ones, the low word 0xFFFFFFF9. */
    CHECK_EQ_INT(s_cpu.r[6], 0xFFFFFFFFu);
    CHECK_EQ_INT(s_cpu.r[7], 0xFFFFFFF9u);
    CHECK((s_cpu.cpsr & DQ_CPSR_N_BIT) != 0u);
    CHECK((s_cpu.cpsr & DQ_CPSR_Z_BIT) == 0u);

    /* UNPREDICTABLE forms inside the class are named refusals. */
    const struct {
        uint32_t insn;
        const char *detail;
    } refused[] = {
        {0xE000019Fu, "pc"},      /* MUL r0,r15,r1 */
        {0xE0800192u, "multiply"}, /* UMULL r0,r0,r1,r2 */
        {0xE00F0291u, "pc"},      /* MUL r15,r1,r2 */
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0, refused[i].insn);
        dq_guest_cpu before;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
    }
}

TEST_CASE(test_interp_psr_transfer) {
    setup();
    /* 0: MSR CPSR_f,#0xF0000000 (0xF0 ror 8); 4: MRS r0,CPSR;
     * 8: MOV r13,#5; 12: MOV r14,#6; 16: MSR CPSR_fsxc,r7 (IRQ, I|F). */
    emit(0, 0xE328F4F0u);
    emit(4, 0xE10F0000u);
    emit(8, 0xE3A0D005u);
    emit(12, 0xE3A0E006u);
    emit(16, 0xE12FF007u);
    s_cpu.r[7] = 0x000000D2u; /* IRQ (0x12), I and F set */
    s_interp.stop_pc = BASE + 20u;

    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.cpsr, 0xF00000D3u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], 0xF00000D3u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[13], 5u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[14], 6u);
    /* The bank switch saves Supervisor SP/LR and loads the IRQ bank. */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_cpu_get_mode(&s_cpu), DQ_CPU_MODE_IRQ);
    CHECK_EQ_INT(s_cpu.r[13], 0u);
    CHECK_EQ_INT(s_cpu.r[14], 0u);
    CHECK_EQ_INT(s_cpu.banked_sp[3], 5u);
    CHECK_EQ_INT(s_cpu.banked_lr[3], 6u);

    /* MRS SPSR reads the current bank's saved status. */
    setup();
    emit(0, 0xE14F7000u); /* MRS r7,SPSR */
    CHECK(dq_cpu_set_spsr(&s_cpu, DQ_CPU_MODE_SUPERVISOR, 0xA5A5A5A5u));
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[7], 0xA5A5A5A5u);

    /* In User mode only the flags are writable, and mode bits cannot change. */
    setup();
    emit(0, 0xE12FF000u); /* MSR CPSR_fsxc,r0 */
    CHECK(dq_cpu_set_mode(&s_cpu, DQ_CPU_MODE_USER));
    CHECK_EQ_INT(s_cpu.cpsr, 0x000000D0u);
    s_cpu.r[0] = 0x000000FFu;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.cpsr, 0x000000D0u);

    /* Named refusals: a zero field mask, R15 operands, and an SPSR access in
     * User mode. */
    const struct {
        uint32_t insn;
        uint32_t rm_value;
        bool user_mode;
        const char *detail;
    } refused[] = {
        {0xE120F000u, 0u, false, "psr"}, /* MSR CPSR_<fields>,r0, mask 0 */
        {0xE10FF000u, 0u, false, "pc"},  /* MRS r15,CPSR */
        {0xE128F00Fu, 0u, false, "pc"},  /* MSR CPSR_f,r15 */
        {0xE14F0000u, 0u, true, "psr"},  /* MRS r0,SPSR in User mode */
        {0xE121F000u, 0x00000003u, false, "psr"}, /* illegal mode 3 */
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0, refused[i].insn);
        s_cpu.r[0] = refused[i].rm_value;
        if (refused[i].user_mode) {
            CHECK(dq_cpu_set_mode(&s_cpu, DQ_CPU_MODE_USER));
        }
        dq_guest_cpu before;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
    }
}

TEST_CASE(test_interp_block_transfer) {
    setup();
    /* 0: MOV r0,#0x02000000; 4: MOV r1,#1; 8: MOV r2,#2; 12: MOV r3,#3;
     * 16: STMIA r0,{r1-r3}; 20..28: clear r1-r3; 32: LDMIA r0,{r1-r3};
     * 36: ADD r0,r0,#0x100; 40: STMIB r0,{r1-r3}; 44: LDMIB r0,{r5-r7}. */
    emit(0, 0xE3A00402u);
    emit(4, 0xE3A01001u);
    emit(8, 0xE3A02002u);
    emit(12, 0xE3A03003u);
    emit(16, 0xE880000Eu);
    emit(20, 0xE3A01000u);
    emit(24, 0xE3A02000u);
    emit(28, 0xE3A03000u);
    emit(32, 0xE890000Eu);
    emit(36, 0xE2800C01u); /* ADD r0,r0,#0x100 */
    emit(40, 0xE980000Eu); /* STMIB r0,{r1-r3} */
    emit(44, 0xE99000E0u); /* LDMIB r0,{r5-r7} */

    s_interp.stop_pc = BASE + 48u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 64), DQ_INTERP_STOP);
    CHECK_EQ_INT(s_interp.executed, 12);
    uint32_t word = 0;
    CHECK(dq_bus_read32(&s_bus, BASE, &word));
    CHECK_EQ_INT(word, 1u);
    CHECK(dq_bus_read32(&s_bus, BASE + 4u, &word));
    CHECK_EQ_INT(word, 2u);
    CHECK(dq_bus_read32(&s_bus, BASE + 8u, &word));
    CHECK_EQ_INT(word, 3u);
    CHECK_EQ_INT(s_cpu.r[1], 1u);
    CHECK_EQ_INT(s_cpu.r[2], 2u);
    CHECK_EQ_INT(s_cpu.r[3], 3u);
    /* STMIB r4 = BASE+0x100 writes at +4, +8, +0xC; LDMIB reads r5-r7. */
    CHECK_EQ_INT(s_cpu.r[0], BASE + 0x100u);
    CHECK_EQ_INT(s_cpu.r[5], 1u);
    CHECK_EQ_INT(s_cpu.r[6], 2u);
    CHECK_EQ_INT(s_cpu.r[7], 3u);

    /* DA stores descend below the base; DB descends and loads from there. */
    setup();
    /* 0: MOV r0,#0x02000000; 4: ADD r0,r0,#0x100; 8: MOV r1,#4;
     * 12: MOV r2,#5; 16: MOV r3,#6; 20: STMDA r0,{r1-r3};
     * 24: LDMDA r0,{r5-r7}; 28: STMDB r0,{r1-r3}; 32: LDMDB r0,{r8-r10} */
    emit(0, 0xE3A00402u);
    emit(4, 0xE2800C01u); /* ADD r0,r0,#0x100 */
    emit(8, 0xE3A01004u);
    emit(12, 0xE3A02005u);
    emit(16, 0xE3A03006u);
    emit(20, 0xE800000Eu);
    emit(24, 0xE81000E0u);
    emit(28, 0xE900000Eu);
    emit(32, 0xE9100700u);
    s_interp.stop_pc = BASE + 36u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 64), DQ_INTERP_STOP);
    CHECK_EQ_INT(s_interp.executed, 9);
    /* The DA store puts 4/5/6 at 0xF8/0xFC/0x100 and the DB store then
     * puts 4/5/6 at 0xF4/0xF8/0xFC, so the last write wins. */
    CHECK(dq_bus_read32(&s_bus, BASE + 0x0F4u, &word));
    CHECK_EQ_INT(word, 4u);
    CHECK(dq_bus_read32(&s_bus, BASE + 0x0F8u, &word));
    CHECK_EQ_INT(word, 5u);
    CHECK(dq_bus_read32(&s_bus, BASE + 0x0FCu, &word));
    CHECK_EQ_INT(word, 6u);
    CHECK(dq_bus_read32(&s_bus, BASE + 0x100u, &word));
    CHECK_EQ_INT(word, 6u);
    CHECK_EQ_INT(s_cpu.r[5], 4u);
    CHECK_EQ_INT(s_cpu.r[6], 5u);
    CHECK_EQ_INT(s_cpu.r[7], 6u);
    CHECK_EQ_INT(s_cpu.r[8], 4u);
    CHECK_EQ_INT(s_cpu.r[9], 5u);
    CHECK_EQ_INT(s_cpu.r[10], 6u);

    /* Writeback updates the base after the transfer. */
    setup();
    emit(0, 0xE3A00402u); /* MOV r0,#0x02000000 */
    emit(4, 0xE3A01007u); /* MOV r1,#7 */
    emit(8, 0xE8A00002u); /* STMIA r0!,{r1} */
    s_interp.stop_pc = BASE + 12u;
    CHECK_EQ_INT(dq_interp_run(&s_interp, 8), DQ_INTERP_STOP);
    CHECK_EQ_INT(s_cpu.r[0], BASE + 4u);

    /* Named refusals. */
    const struct {
        uint32_t insn;
        const char *detail;
    } refused[] = {
        {0xE8900000u, "block-transfer"}, /* LDMIA r0,{} */
        {0xE8D00002u, "block-transfer"}, /* LDMIA r0,{r1}^ */
        {0xE8B40010u, "block-transfer"}, /* LDMIA r4!,{r4} */
        {0xE89F0001u, "pc"},             /* LDMIA r15,{r0} */
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0, refused[i].insn);
        s_cpu.r[0] = BASE;
        s_cpu.r[4] = BASE + 0x100u;
        dq_guest_cpu before;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
    }

    /* A mid-transfer bus refusal names the failing access and keeps the
     * transfer already made (a block transfer is not atomic). */
    setup();
    emit(0, 0xE3A01009u); /* MOV r1,#9 */
    emit(4, 0xE3A0200Au); /* MOV r2,#10 */
    emit(8, 0xE8890006u); /* STMIA r9,{r1,r2} */
    s_cpu.r[9] = BASE + 0xFFCu; /* the second store is past the window */
    s_cpu.r[15] = BASE;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_BUS);
    CHECK_EQ_INT(s_interp.fault_addr, BASE + 0x1000u);
    CHECK_EQ_INT(s_interp.fault_width, 4u);
    CHECK(s_interp.fault_write);
    CHECK_EQ_INT(s_interp.executed, 2);
    CHECK(dq_bus_read32(&s_bus, BASE + 0xFFCu, &word));
    CHECK_EQ_INT(word, 9u);
}

/* Data-processing with the PC as destination is a branch (CTR-149): the
 * game's switch jump `addls pc,pc,r0,lsl #2` and `MOV pc,lr`. */
TEST_CASE(test_interp_exception_return) {
    /* CTR-293/CTR-305: restored, no skip. The earlier skip reported that the
     * step never reached `exception_return`; the run is now taken from the same
     * `dq_interp_step` the rest of this file uses, against the same CPU object,
     * so the instruction under test is the one named here. */
    /* CTR-286: the CPSR comes from the SPSR of the mode being left. The first
     * attempt at this test refused as `psr`; the cause was the blanket
     * user-bank refusal in LDM, which rejected `{pc}^` before the return. */
    setup();
    emit(0, 0xE1B0F00Eu); /* MOVS pc,lr */
    s_cpu.r[14] = BASE + 0x40u;
    CHECK(dq_cpu_set_spsr(&s_cpu, DQ_CPU_MODE_SUPERVISOR, 0x40000013u));
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    dq_guest_cpu *cpu = s_interp.cpu; /* the object the step actually writes */
    CHECK_EQ_INT(cpu->cpsr, 0x40000013u);
    CHECK_EQ_INT(s_interp.executed, 1);
    CHECK_EQ_INT(cpu->r[15], BASE + 0x40u);

    /* CTR-305: the old constant here was 0xE8D0F000, whose list is r12-r15
     * (0xF000), so the PC was loaded from BASE+0x8C, which the fixture never
     * wrote; the step returned OK with a restored CPSR and PC 0, and the test
     * was skipped instead of fixed. `{pc}^` is 0x8000 in the list. */
    setup();
    emit(0, 0xE8D08000u); /* LDMIA r0,{pc}^ */
    emit(0x80, BASE + 0x60u);
    s_cpu.r[0] = BASE + 0x80u;
    CHECK(dq_cpu_set_spsr(&s_cpu, DQ_CPU_MODE_SUPERVISOR, 0x40000013u));
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.cpsr, 0x40000013u);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 0x60u);
    CHECK_EQ_INT(s_cpu.r[0], BASE + 0x80u); /* W clear: no writeback */

    /* User mode has no SPSR bank: refused by name, nothing written. */
    setup();
    emit(0, 0xE1B0F00Eu);
    s_cpu.cpsr = (s_cpu.cpsr & ~DQ_CPSR_MODE_MASK) | DQ_CPU_MODE_USER;
    dq_guest_cpu before;
    copy_cpu(&before);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(s_interp.detail, "psr");
    CHECK(same_cpu(&before, &s_cpu));
}

TEST_CASE(test_interp_data_processing_pc_branch) {
    setup();
    /* ADD pc,pc,r0,LSL #2 at BASE with r0 = 1: the result is the
     * instruction address + 8 + 4 = BASE + 12. */
    emit(0, 0xE08FF100u); /* ADD pc,pc,r0,LSL #2 */
    s_cpu.r[0] = 1u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_interp.executed, 1);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 12u);
    /* The PC was read as the address + 8: 1 << 2 = 4, not 0. */

    /* MOV pc,lr is the return that way too. */
    setup();
    emit(0, 0xE1A0F00Eu); /* MOV pc,lr */
    s_cpu.r[14] = BASE + 0x40u;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 0x40u);

    /* A failed condition continues: `ADDNE pc,pc,r0,LSL #2` with Z set is
     * skipped and the PC moves on by 4. */
    setup();
    emit(0, 0x108FF100u); /* ADDNE pc,pc,r0,LSL #2 */
    s_cpu.r[0] = 1u;
    s_cpu.cpsr |= DQ_CPSR_Z_BIT;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 4u);

    /* Refusals: an S-set PC write, a Thumb target (bit 0), an unaligned
     * target (bit 1 with bit 0 clear) and a register-specified shift. */
    const struct {
        uint32_t insn;
        uint32_t r0;
        const char *detail;
    } refused[] = {
        {0xE09FF100u, 1u, "psr"}, /* ADDS pc,...: exception return, no SPSR */
        {0xE1A0F000u, BASE + 1u, "thumb-mode"}, /* MOV pc,r0, bit 0 */
        {0xE1A0F000u, BASE + 2u, "pc"},          /* MOV pc,r0, bit 1 */
        {0xE08FF110u, 0u, "register-shift"},    /* ADD pc,pc,r0,LSL r1 */
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        setup();
        emit(0, refused[i].insn);
        s_cpu.r[0] = refused[i].r0;
        s_cpu.r[1] = 1u;
        dq_guest_cpu before;
        copy_cpu(&before);
        CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
        CHECK_EQ_STR(s_interp.detail, refused[i].detail);
        CHECK_EQ_INT(s_interp.fault_pc, BASE);
        CHECK_EQ_INT(s_interp.executed, 0);
        CHECK(same_cpu(&before, &s_cpu));
    }
}

TEST_CASE(test_interp_clz) {
    setup();
    s_cpu.cpsr = 0x13u | 0xF0000000u; /* SVC, I clear; every flag set */
    s_cpu.r[1] = 0x80000000u;
    s_cpu.r[2] = 0x00010000u;
    s_cpu.r[3] = 0u;
    s_cpu.r[4] = 0xFFFFFFFFu;
    emit(0, 0xE16F0F11u); /* clz r0, r1 */
    emit(4, 0xE16F0F12u); /* clz r0, r2 */
    emit(8, 0xE16F0F13u); /* clz r0, r3 */
    emit(12, 0xE16F0F14u); /* clz r0, r4 */

    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], 0u);
    CHECK_EQ_INT(s_cpu.cpsr & 0xF0000000u, 0xF0000000u); /* flags untouched */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], 15u);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], 32u); /* a zero operand gives 32, not 31 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], 0u);

    /* A failing condition is skipped, not executed. */
    s_cpu.cpsr = 0x13u; /* Z clear */
    emit(16, 0x016F0F12u); /* clzeq r0, r2 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], 0u);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 20u);

    /* R15 as either operand is UNPREDICTABLE. */
    emit(20, 0xE16FFF11u); /* clz r15, r1 */
    const uint32_t before_flags = s_cpu.cpsr;
    const uint32_t before_r0 = s_cpu.r[0];
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_INT(s_interp.fault_pc, BASE + 20u);
    CHECK_EQ_STR(s_interp.detail, "pc");
    CHECK_EQ_INT(s_cpu.cpsr, before_flags);
    CHECK_EQ_INT(s_cpu.r[0], before_r0);
    CHECK_EQ_INT(s_cpu.r[15], BASE + 20u);
}

TEST_CASE(test_interp_irq_entry_at_boundary) {
    /* The bus is mapped at the DTCM base so the handler word sits at the
     * address the BIOS trampoline reads (0x027E3FFC). */
    /* A whole 16 KiB DTCM bank, so the handler word at base + 0x3FFC is
     * inside the window the BIOS trampoline reads. */
    static uint32_t dtcm[0x4000u / sizeof(uint32_t)];
    dq_bus dtcm_bus;
    dq_guest_cpu cpu;
    dq_interp it;
    dq_guest_irq irq;
    memset(dtcm, 0, sizeof dtcm);
    CHECK(dq_bus_init(&dtcm_bus, dtcm, sizeof dtcm, 0x027E0000u));
    CHECK(dq_cpu_init(&cpu));
    cpu.cpsr = 0x13u; /* SVC, I clear */
    cpu.r[15] = 0x027E0000u;
    /* The firmware-supplied IRQ stack: the BIOS entry and the guest trampoline
     * push to it before anything else (CTR-210). */
    cpu.banked_sp[DQ_CPU_BANK_IRQ] = 0x027E3F00u;
    CHECK(dq_interp_init(&it, &cpu, &dtcm_bus));
    it.stop_pc = 0x027E0018u;
    CHECK(dq_bus_write32(&dtcm_bus, 0x027E0000u, 0xE3A00001u)); /* mov r0,#1 */
    CHECK(dq_bus_write32(&dtcm_bus, 0x027E0010u, 0xE3A01002u)); /* mov r1,#2 */
    CHECK(dq_bus_write32(&dtcm_bus, 0x027E0014u, 0xE1A00000u)); /* nop */
    CHECK(dq_bus_write32(&dtcm_bus, 0x027E3FFCu, 0x027E0010u));

    dq_guest_irq_init(&irq);
    irq.ime = 1u;
    irq.ie = DQ_GUEST_IF_TIMER0;
    irq.iflags = DQ_GUEST_IF_TIMER0;
    CHECK(dq_interp_attach_irq(&it, &irq));

    CHECK_EQ_INT(dq_interp_run(&it, 8u), DQ_INTERP_STOP);
    CHECK_EQ_INT(it.irq_entries, 1u);
    CHECK_EQ_INT(cpu.r[0], 0u); /* the interrupted instruction never ran */
    CHECK_EQ_INT(cpu.r[1], 2u); /* the handler executed */
    CHECK_EQ_INT(cpu.cpsr & DQ_CPSR_MODE_MASK, DQ_CPU_MODE_IRQ);
    CHECK(cpu.cpsr & DQ_CPSR_I_BIT);
    CHECK_EQ_INT(cpu.r[14], 0x027E0004u); /* return to the interrupted PC */
    uint32_t spsr = 0;
    CHECK(dq_cpu_get_spsr(&cpu, DQ_CPU_MODE_IRQ, &spsr));
    CHECK_EQ_INT(spsr, 0x13u);

    /* IME clear: the same run executes normally, no exception. */
    CHECK(dq_cpu_init(&cpu));
    cpu.cpsr = 0x13u;
    cpu.r[15] = 0x027E0000u;
    CHECK(dq_interp_init(&it, &cpu, &dtcm_bus));
    it.stop_pc = 0x027E0018u;
    dq_guest_irq_init(&irq);
    irq.ime = 0u;
    irq.ie = DQ_GUEST_IF_TIMER0;
    irq.iflags = DQ_GUEST_IF_TIMER0;
    CHECK(dq_interp_attach_irq(&it, &irq));
    CHECK_EQ_INT(dq_interp_run(&it, 8u), DQ_INTERP_STOP);
    CHECK_EQ_INT(it.irq_entries, 0u);
    CHECK_EQ_INT(cpu.r[0], 1u);
    CHECK_EQ_INT(cpu.r[1], 2u);
    CHECK_EQ_INT(cpu.cpsr & DQ_CPSR_MODE_MASK, 0x13u);

    /* CPSR I set: same request, masked by the CPU. */
    CHECK(dq_cpu_init(&cpu));
    cpu.cpsr = 0x13u | DQ_CPSR_I_BIT;
    cpu.r[15] = 0x027E0000u;
    CHECK(dq_interp_init(&it, &cpu, &dtcm_bus));
    it.stop_pc = 0x027E0018u;
    dq_guest_irq_init(&irq);
    irq.ime = 1u;
    irq.ie = DQ_GUEST_IF_TIMER0;
    irq.iflags = DQ_GUEST_IF_TIMER0;
    CHECK(dq_interp_attach_irq(&it, &irq));
    CHECK_EQ_INT(dq_interp_run(&it, 8u), DQ_INTERP_STOP);
    CHECK_EQ_INT(it.irq_entries, 0u);
    CHECK_EQ_INT(cpu.r[0], 1u);
}

void test_guest_interp_all(void);
void test_guest_interp_all(void) {
    test_interp_default_off();
    test_interp_data_processing_immediate();
    test_interp_data_processing_arithmetic();
    test_interp_data_processing_bitwise();
    test_interp_exception_return();
    test_interp_data_processing_pc_branch();
    test_interp_shifts_and_flags();
    test_interp_register_shift();
    test_interp_branch_and_condition();
    test_interp_load_store();
    test_interp_extra_load_store();
    test_interp_dual_load_store();
    test_interp_multiply();
    test_interp_clz();
    test_interp_irq_entry_at_boundary();
    test_interp_psr_transfer();
    test_interp_block_transfer();
    test_interp_ldm_pc_return();
    test_interp_bx_blx_exchange_state();
    test_interp_coprocessor_app_path();
    test_interp_refusals_leave_state();
    test_interp_run_to_stop_pc();
    test_interp_names_are_locked();
}
