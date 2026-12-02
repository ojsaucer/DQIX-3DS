#include "harness.h"

#include "dqix3ds/guest_cpu.h"

#include <stdint.h>

static void set_flags(dq_guest_cpu *cpu, uint32_t flags) {
    CHECK(dq_cpu_set_cpsr(cpu, (cpu->cpsr & DQ_CPSR_MODE_MASK) | flags));
}

static bool condition(const dq_guest_cpu *cpu, unsigned code) {
    return dq_cpu_condition_passed(cpu, code);
}

TEST_CASE(test_cpu_reset_and_validation) {
    dq_guest_cpu cpu;
    memset(&cpu, 0xAA, sizeof cpu);
    CHECK(dq_cpu_init(&cpu));
    CHECK(dq_cpu_is_initialized(&cpu));
    CHECK_EQ_INT(dq_cpu_get_mode(&cpu), DQ_CPU_MODE_SUPERVISOR);
    CHECK_EQ_INT(cpu.cpsr, DQ_CPU_CPSR_RESET);
    CHECK((cpu.cpsr & DQ_CPSR_T_BIT) == 0);
    CHECK((cpu.cpsr & DQ_CPSR_I_BIT) != 0);
    CHECK((cpu.cpsr & DQ_CPSR_F_BIT) != 0);
    for (unsigned i = 0; i < DQ_CPU_REGISTER_COUNT; i++) {
        CHECK_EQ_INT(cpu.r[i], 0);
    }
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++) {
        CHECK_EQ_INT(cpu.banked_sp[i], 0);
        CHECK_EQ_INT(cpu.banked_lr[i], 0);
        CHECK_EQ_INT(cpu.banked_spsr[i], 0);
    }
    for (unsigned i = 0; i < 5; i++) {
        CHECK_EQ_INT(cpu.r8_12_user[i], 0);
        CHECK_EQ_INT(cpu.r8_12_fiq[i], 0);
    }

    CHECK(!dq_cpu_init(NULL));
    CHECK(!dq_cpu_reset(NULL));
    CHECK(!dq_cpu_is_initialized(NULL));

    dq_guest_cpu blank = {0};
    CHECK(!dq_cpu_is_initialized(&blank));
    CHECK_EQ_INT(dq_cpu_get_mode(&blank), 0);
    CHECK(!dq_cpu_set_mode(&blank, DQ_CPU_MODE_USER));

    CHECK(!dq_cpu_get_reg(NULL, 0, &blank.r[0]));
    CHECK(!dq_cpu_get_reg(&blank, 0, &blank.r[0]));
    CHECK(!dq_cpu_set_reg(&blank, 0, 1));
    CHECK(!dq_cpu_get_cpsr(&blank, &blank.cpsr));
    CHECK(!dq_cpu_set_cpsr(&blank, DQ_CPU_CPSR_RESET));
    CHECK(!dq_cpu_get_spsr(&blank, DQ_CPU_MODE_FIQ, &blank.cpsr));
    CHECK(!dq_cpu_set_spsr(&blank, DQ_CPU_MODE_FIQ, 1));
    CHECK(!dq_cpu_condition_passed(&blank, 0xE));
}

TEST_CASE(test_cpu_register_access) {
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));

    uint32_t value = 0;
    CHECK(dq_cpu_set_reg(&cpu, 0, 0x12345678u));
    CHECK(dq_cpu_get_reg(&cpu, 0, &value));
    CHECK_EQ_INT(value, 0x12345678u);
    CHECK(dq_cpu_set_reg(&cpu, 15, 0x02000800u));
    CHECK(dq_cpu_get_reg(&cpu, 15, &value));
    CHECK_EQ_INT(value, 0x02000800u);

    CHECK(!dq_cpu_set_reg(&cpu, 16, 1));
    CHECK(!dq_cpu_get_reg(&cpu, 16, &value));
    CHECK(!dq_cpu_get_reg(&cpu, 0, NULL));
    CHECK(!dq_cpu_set_reg(NULL, 0, 1));

    uint32_t cpsr_before = cpu.cpsr;
    CHECK(!dq_cpu_set_cpsr(&cpu, 0x14u));
    CHECK_EQ_INT(cpu.cpsr, cpsr_before);
    CHECK(!dq_cpu_set_mode(&cpu, (dq_cpu_mode)0x14));
    CHECK_EQ_INT(cpu.cpsr, cpsr_before);
}

TEST_CASE(test_cpu_mode_banks) {
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));

    CHECK(dq_cpu_set_reg(&cpu, 13, 0x11110000u));
    CHECK(dq_cpu_set_reg(&cpu, 14, 0x22220000u));

    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_FIQ));
    CHECK_EQ_INT(dq_cpu_get_mode(&cpu), DQ_CPU_MODE_FIQ);
    CHECK_EQ_INT(cpu.r[13], 0);
    CHECK_EQ_INT(cpu.r[14], 0);
    CHECK(dq_cpu_set_reg(&cpu, 13, 0x33330000u));
    CHECK(dq_cpu_set_reg(&cpu, 14, 0x44440000u));
    CHECK(dq_cpu_set_spsr(&cpu, DQ_CPU_MODE_FIQ, 0xA0000000u));

    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_SUPERVISOR));
    CHECK_EQ_INT(cpu.r[13], 0x11110000u);
    CHECK_EQ_INT(cpu.r[14], 0x22220000u);
    uint32_t spsr = 0;
    CHECK(dq_cpu_get_spsr(&cpu, DQ_CPU_MODE_FIQ, &spsr));
    CHECK_EQ_INT(spsr, 0xA0000000u);

    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_IRQ));
    CHECK_EQ_INT(cpu.r[13], 0);
    CHECK_EQ_INT(cpu.r[14], 0);
    CHECK(dq_cpu_set_reg(&cpu, 13, 0x55550000u));
    CHECK(dq_cpu_set_reg(&cpu, 14, 0x66660000u));
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_ABORT));
    CHECK_EQ_INT(cpu.r[13], 0);
    CHECK_EQ_INT(cpu.r[14], 0);
    CHECK(dq_cpu_set_reg(&cpu, 13, 0x77770000u));
    CHECK(dq_cpu_set_reg(&cpu, 14, 0x88880000u));
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_UNDEFINED));
    CHECK_EQ_INT(cpu.r[13], 0);
    CHECK_EQ_INT(cpu.r[14], 0);
    CHECK(dq_cpu_set_reg(&cpu, 13, 0x99990000u));
    CHECK(dq_cpu_set_reg(&cpu, 14, 0xAAAA0000u));

    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_IRQ));
    CHECK_EQ_INT(cpu.r[13], 0x55550000u);
    CHECK_EQ_INT(cpu.r[14], 0x66660000u);
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_ABORT));
    CHECK_EQ_INT(cpu.r[13], 0x77770000u);
    CHECK_EQ_INT(cpu.r[14], 0x88880000u);
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_UNDEFINED));
    CHECK_EQ_INT(cpu.r[13], 0x99990000u);
    CHECK_EQ_INT(cpu.r[14], 0xAAAA0000u);
}

TEST_CASE(test_cpu_user_system_share_bank) {
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_USER));
    CHECK(dq_cpu_set_reg(&cpu, 13, 0x11111111u));
    CHECK(dq_cpu_set_reg(&cpu, 14, 0x22222222u));
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_SYSTEM));
    CHECK_EQ_INT(dq_cpu_get_mode(&cpu), DQ_CPU_MODE_SYSTEM);
    CHECK_EQ_INT(cpu.r[13], 0x11111111u);
    CHECK_EQ_INT(cpu.r[14], 0x22222222u);
    CHECK(dq_cpu_set_reg(&cpu, 13, 0x33333333u));
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_USER));
    CHECK_EQ_INT(cpu.r[13], 0x33333333u);
    CHECK_EQ_INT(cpu.r[14], 0x22222222u);
}

TEST_CASE(test_cpu_fiq_extra_bank) {
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));
    for (unsigned i = 0; i < 5; i++) {
        CHECK(dq_cpu_set_reg(&cpu, 8 + i, 0x08000000u + i));
    }

    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_FIQ));
    for (unsigned i = 0; i < 5; i++) {
        CHECK_EQ_INT(cpu.r[8 + i], 0);
        CHECK(dq_cpu_set_reg(&cpu, 8 + i, 0x0F000000u + i));
    }
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_IRQ));
    for (unsigned i = 0; i < 5; i++) {
        CHECK_EQ_INT(cpu.r[8 + i], 0x08000000u + i);
    }
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_FIQ));
    for (unsigned i = 0; i < 5; i++) {
        CHECK_EQ_INT(cpu.r[8 + i], 0x0F000000u + i);
    }
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_USER));
    for (unsigned i = 0; i < 5; i++) {
        CHECK_EQ_INT(cpu.r[8 + i], 0x08000000u + i);
    }
}

TEST_CASE(test_cpu_spsr_storage) {
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));

    const dq_cpu_mode exception_modes[] = {
        DQ_CPU_MODE_FIQ, DQ_CPU_MODE_IRQ, DQ_CPU_MODE_SUPERVISOR,
        DQ_CPU_MODE_ABORT, DQ_CPU_MODE_UNDEFINED,
    };
    uint32_t value = 0;
    for (unsigned i = 0; i < sizeof exception_modes / sizeof exception_modes[0];
         i++) {
        const uint32_t expected = 0x50000000u + i;
        CHECK(dq_cpu_set_spsr(&cpu, exception_modes[i], expected));
        CHECK(dq_cpu_get_spsr(&cpu, exception_modes[i], &value));
        CHECK_EQ_INT(value, expected);
    }

    CHECK(!dq_cpu_set_spsr(&cpu, DQ_CPU_MODE_USER, 1));
    CHECK(!dq_cpu_set_spsr(&cpu, DQ_CPU_MODE_SYSTEM, 1));
    CHECK(!dq_cpu_get_spsr(&cpu, DQ_CPU_MODE_USER, &value));
    CHECK(!dq_cpu_get_spsr(&cpu, DQ_CPU_MODE_SYSTEM, &value));
    CHECK(!dq_cpu_get_spsr(&cpu, (dq_cpu_mode)0x14, &value));
    CHECK(!dq_cpu_get_spsr(&cpu, DQ_CPU_MODE_FIQ, NULL));

    /* SPSR banks survive mode changes and are independent of CPSR flags. */
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_IRQ));
    CHECK(dq_cpu_set_cpsr(&cpu, (cpu.cpsr & DQ_CPSR_MODE_MASK) |
                                      DQ_CPSR_Z_BIT | DQ_CPSR_C_BIT));
    CHECK(dq_cpu_get_spsr(&cpu, DQ_CPU_MODE_IRQ, &value));
    CHECK_EQ_INT(value, 0x50000001u);
    CHECK(dq_cpu_get_spsr(&cpu, DQ_CPU_MODE_FIQ, &value));
    CHECK_EQ_INT(value, 0x50000000u);
}

TEST_CASE(test_cpu_cpsr_and_mode_switch) {
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));

    const uint32_t flags = DQ_CPSR_N_BIT | DQ_CPSR_Z_BIT | DQ_CPSR_C_BIT |
                           DQ_CPSR_V_BIT | DQ_CPSR_Q_BIT | DQ_CPSR_I_BIT |
                           DQ_CPSR_F_BIT | DQ_CPSR_T_BIT;
    CHECK(dq_cpu_set_cpsr(&cpu, flags | DQ_CPU_MODE_IRQ));
    CHECK_EQ_INT(dq_cpu_get_mode(&cpu), DQ_CPU_MODE_IRQ);
    CHECK_EQ_INT(cpu.cpsr, flags | DQ_CPU_MODE_IRQ);
    CHECK((cpu.cpsr & DQ_CPSR_T_BIT) != 0);

    /* Switching modes preserves the current flags. */
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_FIQ));
    CHECK_EQ_INT(cpu.cpsr & ~DQ_CPSR_MODE_MASK, flags);
    CHECK_EQ_INT(dq_cpu_get_mode(&cpu), DQ_CPU_MODE_FIQ);

    const uint32_t before = cpu.cpsr;
    CHECK(!dq_cpu_set_cpsr(&cpu, (before & ~DQ_CPSR_MODE_MASK) | 0x14u));
    CHECK_EQ_INT(cpu.cpsr, before);

    uint32_t cpsr = 0;
    CHECK(dq_cpu_get_cpsr(&cpu, &cpsr));
    CHECK_EQ_INT(cpsr, before);
    CHECK(!dq_cpu_get_cpsr(&cpu, NULL));
}

TEST_CASE(test_cpu_condition_codes) {
    static const struct {
        unsigned code;
        uint32_t true_flags;
        uint32_t false_flags;
    } cases[] = {
        {0x0, DQ_CPSR_Z_BIT, 0},
        {0x1, 0, DQ_CPSR_Z_BIT},
        {0x2, DQ_CPSR_C_BIT, 0},
        {0x3, 0, DQ_CPSR_C_BIT},
        {0x4, DQ_CPSR_N_BIT, 0},
        {0x5, 0, DQ_CPSR_N_BIT},
        {0x6, DQ_CPSR_V_BIT, 0},
        {0x7, 0, DQ_CPSR_V_BIT},
        {0x8, DQ_CPSR_C_BIT, DQ_CPSR_C_BIT | DQ_CPSR_Z_BIT},
        {0x9, DQ_CPSR_Z_BIT, DQ_CPSR_C_BIT},
        {0xA, DQ_CPSR_N_BIT | DQ_CPSR_V_BIT, DQ_CPSR_N_BIT},
        {0xB, DQ_CPSR_N_BIT, DQ_CPSR_N_BIT | DQ_CPSR_V_BIT},
        {0xC, 0, DQ_CPSR_Z_BIT},
        {0xD, DQ_CPSR_Z_BIT, 0},
        {0xE, 0, 0},
        {0xF, 0, 0},
    };

    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const bool always = cases[i].code == 0xE;
        const bool never = cases[i].code == 0xF;
        if (always || never) {
            const bool expected = always;
            set_flags(&cpu, cases[i].true_flags);
            CHECK(condition(&cpu, cases[i].code) == expected);
            set_flags(&cpu, cases[i].false_flags);
            CHECK(condition(&cpu, cases[i].code) == expected);
            continue;
        }
        set_flags(&cpu, cases[i].true_flags);
        CHECK(condition(&cpu, cases[i].code));
        set_flags(&cpu, cases[i].false_flags);
        CHECK(!condition(&cpu, cases[i].code));
    }

    set_flags(&cpu, DQ_CPSR_Z_BIT);
    CHECK(!condition(&cpu, 16));
    CHECK(!condition(NULL, 0xE));
}

void test_guest_cpu_all(void);
void test_guest_cpu_all(void) {
    test_cpu_reset_and_validation();
    test_cpu_register_access();
    test_cpu_mode_banks();
    test_cpu_user_system_share_bank();
    test_cpu_fiq_extra_bank();
    test_cpu_spsr_storage();
    test_cpu_cpsr_and_mode_switch();
    test_cpu_condition_codes();
}
