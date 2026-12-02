/* M2 bridge core tests. A synthetic bank stands in for generated code so the
 * dispatch, exchange, return-stack and fault contracts are checked without any
 * game data. */
#include "harness.h"

#include "dqix3ds/generated_runtime.h"

#include <stdint.h>
#include <string.h>

static unsigned g_calls;

static void fake_arm(void) { g_calls++; }

static bool fake_lookup(void *context, uint32_t addr, unsigned thumb,
                        void (**out_fn)(void)) {
    (void)context;
    if (addr == 0x02000010u && thumb == 0u) {
        *out_fn = fake_arm;
        return true;
    }
    if (addr == 0x02000020u && thumb == 1u) {
        *out_fn = fake_arm;
        return true;
    }
    return false;
}

static const dq_generated_bank g_fake_bank = {
    "synthetic", fake_lookup, NULL, 2u,
};

static uint8_t g_ram[0x1000];

static void setup(dq_runtime *rt, dq_bus *bus, dq_guest_cpu *cpu) {
    g_calls = 0;
    CHECK(dq_bus_init(bus, g_ram, sizeof g_ram, 0x02000000u));
    CHECK(dq_cpu_init(cpu));
    CHECK(dq_runtime_init(rt, cpu, bus));
    CHECK(dq_runtime_register_bank(rt, &g_fake_bank));
}

TEST_CASE(test_runtime_init_and_registration) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;

    CHECK(!dq_runtime_init(NULL, &cpu, &bus));
    CHECK(!dq_runtime_init(&rt, NULL, &bus));
    CHECK(!dq_runtime_init(&rt, &cpu, NULL));

    CHECK(dq_bus_init(&bus, g_ram, sizeof g_ram, 0x02000000u));
    CHECK(dq_cpu_init(&cpu));
    CHECK(dq_runtime_init(&rt, &cpu, &bus));
    CHECK(rt.bank == NULL);

    CHECK(!dq_runtime_register_bank(&rt, NULL));
    dq_generated_bank empty = {"empty", fake_lookup, NULL, 0u};
    CHECK(!dq_runtime_register_bank(&rt, &empty));
    dq_generated_bank no_lookup = {"nolookup", NULL, NULL, 1u};
    CHECK(!dq_runtime_register_bank(&rt, &no_lookup));

    CHECK(dq_runtime_register_bank(&rt, &g_fake_bank));
    CHECK(!dq_runtime_register_bank(&rt, &g_fake_bank)); /* one bank only */

    dq_runtime_unregister_bank(&rt);
    CHECK(rt.bank == NULL);
    CHECK(dq_runtime_register_bank(&rt, &g_fake_bank));

    dq_runtime_reset(&rt);
    CHECK(rt.bank == &g_fake_bank);
    CHECK_EQ_INT(dq_cpu_get_mode(&cpu), DQ_CPU_MODE_SUPERVISOR);
    CHECK_EQ_INT(rt.return_depth, 0);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE);
}

TEST_CASE(test_runtime_dispatch_and_exchange) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);

    /* Bit 0 clear: ARM row, CPSR.T cleared by exchange. */
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPSR_T_BIT | DQ_CPU_MODE_SUPERVISOR));
    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    CHECK_EQ_INT(g_calls, 1);
    CHECK((cpu.cpsr & DQ_CPSR_T_BIT) == 0);
    CHECK_EQ_INT(cpu.r[15], 0x02000010u);
    CHECK_EQ_INT(rt.dispatches, 1);
    CHECK_EQ_INT(rt.exchanges, 1);

    /* Bit 0 set: THUMB row, CPSR.T set. */
    g_calls = 0;
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPU_MODE_SUPERVISOR));
    CHECK(dq_runtime_enter(&rt, 0x02000021u));
    CHECK_EQ_INT(g_calls, 1);
    CHECK((cpu.cpsr & DQ_CPSR_T_BIT) != 0);
    CHECK_EQ_INT(cpu.r[15], 0x02000020u);

    /* No row: visible miss, slice stops, no fabricated call. */
    g_calls = 0;
    CHECK(!dq_runtime_enter(&rt, 0x02000030u));
    CHECK_EQ_INT(g_calls, 0);
    CHECK_EQ_INT(rt.misses, 1);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_DISPATCH);
    CHECK_EQ_INT(rt.fault_pc, 0x02000030u);
    CHECK(dq_runtime_stopped(&rt));

    dq_runtime_reset(&rt); /* hands the active slot back, clears the fault */
    CHECK(dq_runtime_active() == NULL);
}

TEST_CASE(test_runtime_requires_bank) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    g_calls = 0;
    CHECK(dq_bus_init(&bus, g_ram, sizeof g_ram, 0x02000000u));
    CHECK(dq_cpu_init(&cpu));
    CHECK(dq_runtime_init(&rt, &cpu, &bus));
    CHECK(!dq_runtime_enter(&rt, 0x02000010u));
    CHECK_EQ_INT(g_calls, 0);
}

TEST_CASE(test_runtime_return_stack) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);

    dq_runtime_call_push(&rt, 0x02000100u);
    dq_runtime_call_push(&rt, 0x02000200u);
    CHECK_EQ_INT(rt.return_depth, 2);
    CHECK_EQ_INT(rt.pushes, 2);

    CHECK(!dq_runtime_call_should_return(&rt, 0x02000100u));
    CHECK_EQ_INT(rt.return_depth, 2);
    CHECK(dq_runtime_call_should_return(&rt, 0x02000200u));
    CHECK_EQ_INT(rt.return_depth, 1);
    CHECK_EQ_INT(rt.returns, 1);

    dq_runtime_call_cancel(&rt, 0x02000100u);
    CHECK_EQ_INT(rt.return_depth, 0);
    CHECK_EQ_INT(rt.cancelled, 1);
    dq_runtime_call_cancel(&rt, 0x12345678u); /* not on top: ignored */
    CHECK_EQ_INT(rt.cancelled, 1);
}

TEST_CASE(test_runtime_return_stack_overflow) {
    static dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);

    for (unsigned i = 0; i < DQ_RUNTIME_RETURN_STACK_DEPTH; ++i) {
        dq_runtime_call_push(&rt, 0x02000000u + i * 4u);
    }
    CHECK_EQ_INT(rt.return_depth, DQ_RUNTIME_RETURN_STACK_DEPTH);
    CHECK_EQ_INT(rt.overflows, 0);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE);

    dq_runtime_call_push(&rt, 0x0200F000u);
    CHECK_EQ_INT(rt.return_depth, DQ_RUNTIME_RETURN_STACK_DEPTH);
    CHECK_EQ_INT(rt.overflows, 1);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_RETURN_STACK);
    CHECK(dq_runtime_stopped(&rt));
}

TEST_CASE(test_runtime_bus_fault) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);

    CHECK(dq_bus_write32(&bus, 0x02000004u, 0xA5A5A5A5u));
    uint32_t value = 0;
    CHECK(dq_bus_read32(&bus, 0x02000004u, &value));
    CHECK_EQ_INT(value, 0xA5A5A5A5u);

    dq_runtime_bus_fault(&rt, 0x04000000u, 32, true);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_BUS);
    CHECK_EQ_INT(rt.fault_addr, 0x04000000u);
    CHECK_EQ_INT(rt.fault_width, 32);
    CHECK(rt.fault_write);
    CHECK(dq_runtime_stopped(&rt));
}

TEST_CASE(test_runtime_budget_and_stop) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);

    CHECK(!dq_runtime_should_yield(&rt));
    dq_runtime_set_instruction_budget(&rt, 10);
    rt.insns = 9;
    CHECK(!dq_runtime_should_yield(&rt));
    rt.insns = 10;
    CHECK(dq_runtime_should_yield(&rt));

    dq_runtime_set_instruction_budget(&rt, 0); /* zero means unlimited */
    CHECK(!dq_runtime_should_yield(&rt));

    dq_runtime_request_stop(&rt);
    CHECK(dq_runtime_stopped(&rt));
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_STOP);
    dq_runtime_request_stop(&rt); /* idempotent */
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_STOP);
}

TEST_CASE(test_runtime_active_cpu_and_flags) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);

    CHECK(dq_runtime_active() == NULL);
    CHECK(dq_runtime_active_cpu() == NULL);
    CHECK(!arm_cond_passes(0xEu)); /* inert without an active runtime */

    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    CHECK(dq_runtime_active() == &rt);
    CHECK(dq_runtime_active_cpu() == &cpu);
    CHECK(arm_cond_passes(0xEu)); /* AL */

    arm_set_nz(0u);
    CHECK((cpu.cpsr & DQ_CPSR_Z_BIT) != 0);
    CHECK((cpu.cpsr & DQ_CPSR_N_BIT) == 0);

    arm_set_nz(0x80000000u);
    CHECK((cpu.cpsr & DQ_CPSR_N_BIT) != 0);
    CHECK((cpu.cpsr & DQ_CPSR_Z_BIT) == 0);

    arm_set_nzcv_sub(1u, 2u, 0xFFFFFFFFu);
    CHECK((cpu.cpsr & DQ_CPSR_C_BIT) == 0); /* borrow */
    CHECK((cpu.cpsr & DQ_CPSR_N_BIT) != 0);

    arm_set_nzcv_add(0xFFFFFFFFu, 1u, 0u);
    CHECK((cpu.cpsr & DQ_CPSR_C_BIT) != 0);
    CHECK((cpu.cpsr & DQ_CPSR_Z_BIT) != 0);

    CHECK_EQ_INT(arm_shift_lsl(1u, 4u, 0), 16u);
    CHECK_EQ_INT(arm_shift_lsr(0x80000000u, 31u, 0), 1u);
    CHECK_EQ_INT(arm_shift_asr(0x80000000u, 31u, 0), 0xFFFFFFFFu);
    CHECK_EQ_INT(arm_shift_ror(0x12345678u, 8u, 0), 0x78123456u);
    CHECK_EQ_INT(runtime_clz(1u), 31u);
    CHECK_EQ_INT(runtime_clz(0u), 32u);
}

TEST_CASE(test_runtime_psr_and_coprocessor) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);
    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    CHECK(dq_runtime_active() == &rt);
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPU_CPSR_RESET));

    /* Byte 0 (control) merges; the other bytes stay untouched. */
    runtime_msr_cpsr(0x0000001Fu, 0x1u);
    CHECK_EQ_INT(cpu.cpsr & 0xFFu, 0x1Fu);
    CHECK_EQ_INT(cpu.cpsr & 0xFFFFFF00u,
                  DQ_CPU_CPSR_RESET & 0xFFFFFF00u);

    /* User mode: only the flags byte is writable. */
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPU_MODE_USER));
    runtime_msr_cpsr(0x80000013u, 0xFu);
    CHECK_EQ_INT(cpu.cpsr & DQ_CPSR_MODE_MASK, DQ_CPU_MODE_USER);
    CHECK((cpu.cpsr & DQ_CPSR_N_BIT) != 0);

    /* CP15 cache maintenance (CRn 7) is a documented no-op. */
    runtime_coproc_write(15u, 0u, 7u, 10u, 4u, 0u);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE);
    CHECK_EQ_INT(runtime_coproc_read(15u, 0u, 7u, 0u, 0u), 0u);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE);

    /* Any other CP15 access would reconfigure a memory map that this
     * runtime does not have: it fails visibly. */
    runtime_coproc_write(15u, 0u, 1u, 0u, 0u, 1u);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);
    CHECK(dq_runtime_stopped(&rt));

    /* Exception return restores CPSR from SPSR and sets PC. */
    dq_runtime_reset(&rt);
    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPU_CPSR_RESET));
    CHECK(dq_cpu_set_spsr(&cpu, DQ_CPU_MODE_SUPERVISOR,
                          DQ_CPU_MODE_SYSTEM | DQ_CPSR_I_BIT));
    runtime_exception_return(0x02000100u);
    CHECK_EQ_INT(dq_cpu_get_mode(&cpu), DQ_CPU_MODE_SYSTEM);
    CHECK_EQ_INT(cpu.r[15], 0x02000100u);

    /* User/System have no SPSR: only the PC changes. */
    dq_runtime_reset(&rt);
    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPU_MODE_USER));
    runtime_exception_return(0x02000200u);
    CHECK_EQ_INT(dq_cpu_get_mode(&cpu), DQ_CPU_MODE_USER);
    CHECK_EQ_INT(cpu.r[15], 0x02000200u);
}

void test_generated_runtime_all(void);
void test_generated_runtime_all(void) {
    test_runtime_init_and_registration();
    test_runtime_dispatch_and_exchange();
    test_runtime_requires_bank();
    test_runtime_return_stack();
    test_runtime_return_stack_overflow();
    test_runtime_bus_fault();
    test_runtime_budget_and_stop();
    test_runtime_active_cpu_and_flags();
    test_runtime_psr_and_coprocessor();
}
