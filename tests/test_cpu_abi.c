/* DQ-CPU-ABI-1 host tests.
 *
 * The mirror struct below is written out independently of dq_guest_cpu, so a
 * silent field reorder in either one fails the compile-time asserts. Runtime
 * checks use memcpy rather than pointer type punning: the ABI claim is about
 * bytes, and copying proves byte correspondence without relying on an aliasing
 * rule the compiler is free to break.
 */
#include "harness.h"

#include "dqix3ds/cpu_abi.h"

#include <stdint.h>
#include <string.h>

typedef struct test_arm_cpu_state {
    uint32_t R[16];
    uint32_t cpsr;
    uint32_t banked_sp[6];
    uint32_t banked_lr[6];
    uint32_t banked_spsr[6];
    uint32_t r8_12_user[5];
    uint32_t r8_12_fiq[5];
} test_arm_cpu_state;

DQ_CPU_ABI_ASSERT(test_arm_cpu_state);

TEST_CASE(test_cpu_abi_layout) {
    CHECK_EQ_INT(sizeof(dq_guest_cpu), 180);
    CHECK_EQ_INT(DQ_CPU_STATE_WORDS, 45);
    CHECK_EQ_INT(DQ_CPU_ABI_BYTES, 180);
    CHECK_EQ_INT(sizeof(test_arm_cpu_state), sizeof(dq_guest_cpu));
}

TEST_CASE(test_cpu_abi_read_through) {
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));

    CHECK(dq_cpu_set_reg(&cpu, 0, 0x11223344u));
    CHECK(dq_cpu_set_reg(&cpu, 12, 0xAABBCCDDu));
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPSR_Z_BIT | DQ_CPSR_C_BIT |
                                    DQ_CPU_MODE_SUPERVISOR));
    CHECK(dq_cpu_set_spsr(&cpu, DQ_CPU_MODE_IRQ, 0x60000000u));

    test_arm_cpu_state view;
    memcpy(&view, &cpu, sizeof view);

    CHECK_EQ_INT(view.R[0], 0x11223344u);
    CHECK_EQ_INT(view.R[12], 0xAABBCCDDu);
    CHECK_EQ_INT(view.cpsr, cpu.cpsr);
    CHECK_EQ_INT(view.banked_spsr[2], 0x60000000u);
    CHECK_EQ_INT(view.R[13], 0u);
    CHECK_EQ_INT(view.R[15], 0u);
}

TEST_CASE(test_cpu_abi_write_through) {
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));

    /* Simulate a generated bank writing R1/R2/SP/PC and CPSR directly. */
    test_arm_cpu_state view;
    memset(&view, 0, sizeof view);
    view.R[1] = 0x55667788u;
    view.R[2] = 0x99AABBCCu;
    view.R[13] = 0x022FFF00u;
    view.R[15] = 0x0208DA18u;
    view.cpsr = DQ_CPSR_T_BIT | DQ_CPU_MODE_SUPERVISOR;
    view.banked_sp[1] = 0x0F000000u; /* FIQ bank */
    memcpy(&cpu, &view, sizeof view);

    uint32_t value = 0;
    CHECK(dq_cpu_get_reg(&cpu, 1, &value));
    CHECK_EQ_INT(value, 0x55667788u);
    CHECK(dq_cpu_get_reg(&cpu, 2, &value));
    CHECK_EQ_INT(value, 0x99AABBCCu);
    CHECK(dq_cpu_get_reg(&cpu, 13, &value));
    CHECK_EQ_INT(value, 0x022FFF00u);
    CHECK(dq_cpu_get_reg(&cpu, 15, &value));
    CHECK_EQ_INT(value, 0x0208DA18u);
    CHECK_EQ_INT(dq_cpu_get_mode(&cpu), DQ_CPU_MODE_SUPERVISOR);
    CHECK((cpu.cpsr & DQ_CPSR_T_BIT) != 0);
    CHECK_EQ_INT(cpu.banked_sp[DQ_CPU_BANK_FIQ], 0x0F000000u);
}

TEST_CASE(test_cpu_abi_mode_switch_visible_to_generated_code) {
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));
    CHECK(dq_cpu_set_reg(&cpu, 13, 0x03000000u));
    CHECK(dq_cpu_set_reg(&cpu, 14, 0x03000004u));
    CHECK(dq_cpu_set_reg(&cpu, 8, 0x11111111u));

    /* Entering FIQ must save SP/LR and the shared r8-r12 into the arrays the
     * generated code reads. */
    CHECK(dq_cpu_set_mode(&cpu, DQ_CPU_MODE_FIQ));

    test_arm_cpu_state view;
    memcpy(&view, &cpu, sizeof view);
    CHECK_EQ_INT(view.banked_sp[DQ_CPU_BANK_SUPERVISOR], 0x03000000u);
    CHECK_EQ_INT(view.banked_lr[DQ_CPU_BANK_SUPERVISOR], 0x03000004u);
    CHECK_EQ_INT(view.r8_12_user[0], 0x11111111u);
    CHECK_EQ_INT(view.R[13], 0u);
    CHECK_EQ_INT((view.cpsr & DQ_CPSR_MODE_MASK), DQ_CPU_MODE_FIQ);
}

TEST_CASE(test_cpu_bind) {
    test_arm_cpu_state state;
    memset(&state, 0, sizeof state);
    state.cpsr = DQ_CPU_CPSR_RESET;

    dq_guest_cpu *cpu = dq_cpu_bind(&state);
    CHECK(cpu != NULL);
    CHECK(cpu == (dq_guest_cpu *)(void *)&state);
    if (cpu != NULL) {
        CHECK_EQ_INT(dq_cpu_get_mode(cpu), DQ_CPU_MODE_SUPERVISOR);
        CHECK(dq_cpu_get_reg(cpu, 0, &state.R[1]));
        CHECK_EQ_INT(state.R[1], 0u);
    }

    /* A zeroed object is not a usable CPU state: mode 0 is not an ARM mode. */
    test_arm_cpu_state zeroed;
    memset(&zeroed, 0, sizeof zeroed);
    CHECK(dq_cpu_bind(&zeroed) == NULL);

    /* An illegal mode is rejected without touching memory. */
    test_arm_cpu_state illegal;
    memset(&illegal, 0, sizeof illegal);
    illegal.cpsr = 0x14u;
    CHECK(dq_cpu_bind(&illegal) == NULL);
    CHECK_EQ_INT(illegal.cpsr, 0x14u);

    CHECK(dq_cpu_bind(NULL) == NULL);
}

void test_cpu_abi_all(void);
void test_cpu_abi_all(void) {
    test_cpu_abi_layout();
    test_cpu_abi_read_through();
    test_cpu_abi_write_through();
    test_cpu_abi_mode_switch_visible_to_generated_code();
    test_cpu_bind();
}
