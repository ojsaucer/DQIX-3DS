/* M2 bridge core tests. A synthetic bank stands in for generated code so the
 * dispatch, exchange, return-stack and fault contracts are checked without any
 * game data. */
#include "harness.h"

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/runtime_abi.h"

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

    const char *refused = "sentinel";
    CHECK(!dq_runtime_register_bank(&rt, NULL));
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, NULL, &refused),
                  DQ_BANK_NULL_BANK);
    CHECK(refused == NULL);
    dq_generated_bank empty = {"empty", fake_lookup, NULL, 0u};
    CHECK(!dq_runtime_register_bank(&rt, &empty));
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &empty, &refused),
                  DQ_BANK_EMPTY);
    dq_generated_bank no_lookup = {"nolookup", NULL, NULL, 1u};
    CHECK(!dq_runtime_register_bank(&rt, &no_lookup));
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &no_lookup, &refused),
                  DQ_BANK_MISSING_LOOKUP);
    dq_generated_bank no_id = {NULL, fake_lookup, NULL, 1u};
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &no_id, &refused),
                  DQ_BANK_MISSING_ID);
    dq_generated_bank blank_id = {"", fake_lookup, NULL, 1u};
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &blank_id, &refused),
                  DQ_BANK_MISSING_ID);
    CHECK_EQ_STR(dq_bank_register_result_str(DQ_BANK_MISSING_ID),
                 "missing-id");
    CHECK_EQ_STR(dq_bank_register_result_str(DQ_BANK_ACCEPTED), "accepted");
    CHECK_EQ_INT(dq_runtime_bank_count(&rt), 0);

    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &g_fake_bank, &refused),
                  DQ_BANK_ACCEPTED);
    CHECK(refused == NULL);
    CHECK_EQ_INT(dq_runtime_bank_count(&rt), 1);
    CHECK(dq_runtime_active_bank(&rt) == &g_fake_bank);

    /* A second bank with the same id is refused and names the id; a second
     * bank with its own id is accepted (M2-102). */
    refused = NULL;
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &g_fake_bank, &refused),
                  DQ_BANK_DUPLICATE_ID);
    CHECK_EQ_STR(refused, "synthetic");
    CHECK_EQ_STR(dq_bank_register_result_str(DQ_BANK_DUPLICATE_ID),
                 "duplicate-id");
    CHECK_EQ_INT(dq_runtime_bank_count(&rt), 1);

    dq_runtime_unregister_bank(&rt);
    CHECK(rt.bank == NULL);
    CHECK_EQ_INT(dq_runtime_bank_count(&rt), 0);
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

    /* CDP has no ARM-visible result and no modelled coprocessor: a banked one
     * is code this runtime cannot run, so it fails visibly too. */
    dq_runtime_reset(&rt);
    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    cpu.r[15] = 0x02000010u;
    runtime_coproc_cdp(15u, 0u, 7u, 10u, 0u);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);
    CHECK_EQ_INT(rt.fault_pc, 0x02000010u);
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

/* CTR-200: the bank's MSR/MRS SPSR and LDM/STM-with-S user-register helpers.
 * No emitted body reached them until an authoritative seed decoded past its
 * first branch, so they enter the bridge with their own checks. */
TEST_CASE(test_bank_spsr_and_user_regs) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);
    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPU_CPSR_RESET));

    /* Byte-granular SPSR write: only the bytes the mask selects change. */
    CHECK(dq_cpu_set_spsr(&cpu, DQ_CPU_MODE_SUPERVISOR, 0x11223344u));
    runtime_msr_spsr(0xAABBCCDDu, 0x3u);
    CHECK_EQ_INT(runtime_mrs_spsr(), 0x1122CCDDu);
    runtime_msr_spsr(0u, 0xCu);
    CHECK_EQ_INT(runtime_mrs_spsr(), 0x0000CCDDu);

    /* User/System have no SPSR: the read is zero and the write is ignored. */
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPU_MODE_USER));
    runtime_msr_spsr(0xFFFFFFFFu, 0xFu);
    CHECK_EQ_INT(runtime_mrs_spsr(), 0u);

    /* LDM/STM^ user view: r13/r14 address the User bank, not the active one. */
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPU_CPSR_RESET));
    cpu.banked_sp[DQ_CPU_BANK_USER] = 0x11111111u;
    cpu.banked_lr[DQ_CPU_BANK_USER] = 0x22222222u;
    const uint32_t supervisor_sp = cpu.r[13];
    const uint32_t supervisor_lr = cpu.r[14];
    runtime_write_user_reg(13u, 0x33333333u);
    runtime_write_user_reg(14u, 0x44444444u);
    CHECK_EQ_INT(cpu.banked_sp[DQ_CPU_BANK_USER], 0x33333333u);
    CHECK_EQ_INT(cpu.banked_lr[DQ_CPU_BANK_USER], 0x44444444u);
    CHECK_EQ_INT(cpu.r[13], supervisor_sp);
    CHECK_EQ_INT(cpu.r[14], supervisor_lr);
    CHECK_EQ_INT(runtime_read_user_reg(13u), 0x33333333u);
    CHECK_EQ_INT(runtime_read_user_reg(14u), 0x44444444u);

    /* r8-r12 are banked only in FIQ: the user view passes beside it. */
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPU_MODE_FIQ));
    cpu.r8_12_user[0] = 0u;
    runtime_write_user_reg(8u, 0x55555555u);
    CHECK_EQ_INT(cpu.r8_12_user[0], 0x55555555u);
    CHECK_EQ_INT(runtime_read_user_reg(8u), 0x55555555u);
    runtime_write_user_reg(0u, 0x66666666u);
    CHECK_EQ_INT(cpu.r[0], 0x66666666u);
}

/* M2-102: a second bank's lookup, so both banks can be linked into one
 * binary and each resolves through dispatch. */
static bool overlay_lookup(void *context, uint32_t addr, unsigned thumb,
                           void (**out_fn)(void)) {
    (void)context;
    if (addr == 0x03000010u && thumb == 0u) {
        *out_fn = fake_arm;
        return true;
    }
    return false;
}

static const dq_generated_bank g_overlay_bank = {
    "overlay-30", overlay_lookup, NULL, 1u,
};

TEST_CASE(test_bank_hits_follow_unregister) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);
    CHECK(dq_runtime_register_bank(&rt, &g_overlay_bank));

    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    dq_runtime_dispatch(&rt, 0x03000010u, true);
    CHECK_EQ_INT(rt.bank_hits[0], 1u);
    CHECK_EQ_INT(rt.bank_hits[1], 1u);

    /* Removing the active bank shifts the counters with the ids, so a hit
     * never lands on the wrong bank. */
    dq_runtime_unregister_bank(&rt);
    CHECK_EQ_INT(rt.bank_count, 1u);
    CHECK(rt.banks[0] == &g_overlay_bank);
    CHECK_EQ_INT(rt.bank_hits[0], 1u);
    CHECK_EQ_INT(rt.bank_hits[1], 0u);

    dq_runtime_dispatch(&rt, 0x03000010u, true);
    CHECK_EQ_INT(rt.bank_hits[0], 2u);
}

TEST_CASE(test_runtime_two_banks_dispatch) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);

    /* The first registration is active; the second is registered beside it. */
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &g_overlay_bank, NULL),
                  DQ_BANK_ACCEPTED);
    CHECK_EQ_INT(dq_runtime_bank_count(&rt), 2);
    CHECK(dq_runtime_active_bank(&rt) == &g_fake_bank);

    g_calls = 0;
    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    CHECK_EQ_INT(g_calls, 1);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE);

    /* A call into the overlay resolves through the registry; the exchange
     * semantics are the same as a same-bank dispatch. */
    CHECK(dq_cpu_set_cpsr(&cpu, DQ_CPSR_T_BIT | DQ_CPU_MODE_SUPERVISOR));
    dq_runtime_dispatch(&rt, 0x03000010u, true);
    CHECK_EQ_INT(g_calls, 2);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE);
    CHECK((cpu.cpsr & DQ_CPSR_T_BIT) == 0);
    CHECK_EQ_INT(cpu.r[15], 0x03000010u);

    /* The counters prove which bank answered, rather than inferring it from
     * the address (CTR-203). */
    CHECK_EQ_INT(rt.bank_hits[0], 1u); /* synthetic answered 0x02000010 */
    CHECK_EQ_INT(rt.bank_hits[1], 1u); /* overlay-30 answered 0x03000010 */

    /* An address in neither bank is a named miss, not a silent jump. */
    dq_runtime_dispatch(&rt, 0x04000000u, false);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_DISPATCH);
    CHECK_EQ_INT(rt.fault_pc, 0x04000000u);
    CHECK_EQ_INT(g_calls, 2);

    /* Selecting by id changes which bank answers first; entering uses it. */
    dq_runtime_reset(&rt);
    CHECK_EQ_INT(rt.bank_hits[0], 0u);
    CHECK_EQ_INT(rt.bank_hits[1], 0u);
    CHECK(dq_runtime_select_bank(&rt, "overlay-30"));
    CHECK(dq_runtime_active_bank(&rt) == &g_overlay_bank);
    CHECK(!dq_runtime_select_bank(&rt, "not-registered"));
    CHECK(!dq_runtime_select_bank(&rt, NULL));
    CHECK(dq_runtime_active_bank(&rt) == &g_overlay_bank);
    CHECK(dq_runtime_enter(&rt, 0x03000010u));
    CHECK_EQ_INT(g_calls, 3);

    /* Unregistering removes the active bank only; the other one answers. */
    dq_runtime_unregister_bank(&rt);
    CHECK_EQ_INT(dq_runtime_bank_count(&rt), 1);
    CHECK(dq_runtime_active_bank(&rt) == &g_fake_bank);
    CHECK(dq_runtime_select_bank(&rt, "overlay-30") == false);
    g_calls = 0;
    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    CHECK_EQ_INT(g_calls, 1);

    /* A bank is linked once: re-adding by id is refused. */
    const char *refused = NULL;
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &g_overlay_bank, &refused),
                  DQ_BANK_ACCEPTED);
    refused = NULL;
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &g_overlay_bank, &refused),
                  DQ_BANK_DUPLICATE_ID);
    CHECK_EQ_STR(refused, "overlay-30");
}

TEST_CASE(test_runtime_bank_registry_full) {
    static dq_generated_bank banks[DQ_RUNTIME_MAX_BANKS + 1u];
    static const char *const ids[DQ_RUNTIME_MAX_BANKS + 1u] = {
        "bank-0", "bank-1", "bank-2", "bank-3",
        "bank-4", "bank-5", "bank-6", "bank-7", "bank-8",
    };
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    g_calls = 0;
    CHECK(dq_bus_init(&bus, g_ram, sizeof g_ram, 0x02000000u));
    CHECK(dq_cpu_init(&cpu));
    CHECK(dq_runtime_init(&rt, &cpu, &bus));
    for (unsigned i = 0; i < DQ_RUNTIME_MAX_BANKS + 1u; ++i) {
        banks[i].id = ids[i];
        banks[i].lookup = fake_lookup;
        banks[i].context = NULL;
        banks[i].count = 1u;
    }
    for (unsigned i = 0; i < DQ_RUNTIME_MAX_BANKS; ++i) {
        CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &banks[i], NULL),
                      DQ_BANK_ACCEPTED);
    }
    CHECK_EQ_INT(dq_runtime_bank_count(&rt), DQ_RUNTIME_MAX_BANKS);
    CHECK_EQ_INT(dq_runtime_register_bank_ex(&rt, &banks[DQ_RUNTIME_MAX_BANKS],
                                             NULL),
                  DQ_BANK_FULL);
    CHECK_EQ_STR(dq_bank_register_result_str(DQ_BANK_FULL), "full");
    CHECK_EQ_INT(dq_runtime_bank_count(&rt), DQ_RUNTIME_MAX_BANKS);
}

/* M2-101: the reference runtime ABI the bridge supplies for a real emitted
 * bank. The same `dq_runtime` serves it; a link slot takes the literal
 * dispatch path, so no slot cache is written. */
static unsigned abi_test_cpu_index(void) {
    return g_nds_active == 1 ? 1u : 0u;
}

TEST_CASE(test_abi_link_slots_dispatch_literally) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);
    CHECK(dq_runtime_enter(&rt, 0x02000010u));
    CHECK_EQ_INT(g_calls, 1); /* entering dispatched the entry body */

    dq_runtime_link_slot slot;
    slot.fn = NULL;
    slot.key = 0u;
    slot.target_pc = 0x02000010u;
    slot.guard = NULL;

    runtime_link_call(&slot);
    runtime_link_branch(&slot);
    runtime_link_fallthrough(&slot);

    CHECK_EQ_INT(g_calls, 4); /* three literal dispatches ran the body */
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE);
    CHECK(slot.fn == NULL); /* no cache: the slot is left untouched */
    CHECK(slot.key == 0u);
}

TEST_CASE(test_abi_call_stack_and_cancel) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    setup(&rt, &bus, &cpu);
    CHECK(dq_runtime_enter(&rt, 0x02000010u));

    runtime_call_push_return(0x02000100u);
    CHECK_EQ_INT(rt.return_depth, 1);
    CHECK_EQ_INT(runtime_call_should_return(0x02000104u), 0); /* not top */
    CHECK_EQ_INT(runtime_call_should_return(0x02000100u), 1);
    CHECK_EQ_INT(rt.return_depth, 0);

    runtime_call_push_return(0x02000300u);
    runtime_call_cancel_return(0x02000300u); /* unwinds without a return */
    CHECK_EQ_INT(rt.return_depth, 0);
    CHECK_EQ_INT(rt.cancelled, 1);

    runtime_call_cancel_return(0x02000300u); /* empty stack: ignored */
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE);
    CHECK_EQ_INT(runtime_call_should_return(0x02000300u), 0);
}

TEST_CASE(test_abi_unknown_dispatch_records_fault) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    const unsigned index = abi_test_cpu_index();
    const uint64_t saved = g_insn_count[index];
    setup(&rt, &bus, &cpu);
    CHECK(dq_runtime_enter(&rt, 0x02000010u));

    g_insn_count[index] = 0u;
    runtime_insn_slow();
    CHECK_EQ_INT(g_insn_count[index], 1);
    runtime_tick_slow(7u);
    CHECK(g_runtime_cycles >= 7u);
    g_insn_count[index] = saved;

    /* A PC the bank cannot resolve is a named dispatch fault, not a silent
     * return; the run stops there. */
    runtime_dispatch(0x02000030u);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_DISPATCH);
    CHECK(dq_runtime_stopped(&rt));

    dq_runtime_reset(&rt);
    CHECK(dq_runtime_active() == NULL);
    runtime_dispatch_bad_entry(0x02000040u); /* no runtime: inert */
}

TEST_CASE(test_abi_slice_yield_is_budget_driven) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    const unsigned index = abi_test_cpu_index();
    const uint64_t saved = g_insn_count[index];
    setup(&rt, &bus, &cpu);
    CHECK(dq_runtime_enter(&rt, 0x02000010u));

    g_insn_count[index] = 0u;
    dq_runtime_set_instruction_budget(&rt, 0u);
    CHECK_EQ_INT(runtime_slice_yield(), 0); /* no budget: never yields */

    dq_runtime_set_instruction_budget(&rt, 2u);
    runtime_insn_slow();
    CHECK_EQ_INT(runtime_slice_yield(), 0);
    runtime_insn_slow();
    CHECK_EQ_INT(runtime_slice_yield(), 1); /* deterministic budget */
    CHECK_EQ_INT(runtime_should_yield_slow(), 1);

    dq_runtime_set_instruction_budget(&rt, 0u);
    CHECK_EQ_INT(runtime_slice_yield(), 0);
    g_insn_count[index] = saved;

    /* No active runtime: a yield cannot be claimed. */
    dq_runtime_reset(&rt);
    CHECK_EQ_INT(runtime_slice_yield(), 0);
}

/* M2-114: the reset entry has no generated body, so a caller runs it through
 * the interpreter. The words below are ARM encodings (not game bytes) and the
 * bus is the one generated code sees. */
static dq_ds_io g_interp_io;

static void setup_interpreted(dq_runtime *rt, dq_bus *bus, dq_guest_cpu *cpu,
                               dq_interp *it) {
    memset(g_ram, 0, sizeof g_ram);
    CHECK(dq_bus_init(bus, g_ram, sizeof g_ram, 0x02000000u));
    dq_ds_io_init(&g_interp_io);
    CHECK_EQ_INT(dq_ds_io_attach(&g_interp_io, bus), DQ_DS_IO_REGION_COUNT);
    CHECK(dq_cpu_init(cpu));
    CHECK(dq_runtime_init(rt, cpu, bus));
    CHECK(dq_runtime_register_bank(rt, &g_fake_bank));
    CHECK(dq_interp_init(it, cpu, bus));
    it->stop_pc = 0x02001000u; /* the end of this fixture's RAM */
}

TEST_CASE(test_runtime_interpreted_reset_entry) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    dq_interp it;
    setup_interpreted(&rt, &bus, &cpu, &it);

    /* The real reset prologue: mov ip,#0x04000000; str ip,[ip,#0x208]
     * (IME, masked to bit 0); ldrh r0,[ip,#6] (VCOUNT, reads 0);
     * cmp r0,#0; bne back to the poll; bl to the CP15 setup. The
     * halfword executes now, so the observed stop is the CP15 control
     * read inside that helper, after six instructions. */
    CHECK(dq_bus_write32(&bus, 0x02000800u, 0xE3A0C301u));
    CHECK(dq_bus_write32(&bus, 0x02000804u, 0xE58CC208u));
    CHECK(dq_bus_write32(&bus, 0x02000808u, 0xE1DC00B6u));
    CHECK(dq_bus_write32(&bus, 0x0200080Cu, 0xE3500000u)); /* cmp r0,#0 */
    CHECK(dq_bus_write32(&bus, 0x02000810u, 0x1AFFFFFCu)); /* bne to the poll */
    CHECK(dq_bus_write32(&bus, 0x02000814u, 0xEB0000A5u)); /* bl 0x02000AB0 */
    CHECK(dq_bus_write32(&bus, 0x02000AB0u, 0xEE110F10u)); /* mrc p15 */

    CHECK(!dq_runtime_enter_interpreted(&rt, &it, 0x02000800u, 64u));
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);
    CHECK_EQ_INT(rt.fault_pc, 0x02000AB0u);
    CHECK_EQ_STR(rt.fault_detail, "coprocessor");
    CHECK_EQ_INT(it.executed, 6u);
    /* The IME write landed on the modelled register and stays masked. */
    CHECK_EQ_INT(g_interp_io.irq.ime, 0u);
    CHECK_EQ_INT(g_interp_io.reads, 1u); /* the VCOUNT poll ran once */
    CHECK(dq_runtime_stopped(&rt));
}

TEST_CASE(test_runtime_interpreted_stack_block) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    dq_interp it;
    setup_interpreted(&rt, &bus, &cpu, &it);

    /* ldmia r0,{}: an UNPREDICTABLE block transfer (empty list), refused
     * by name before any access, so no base or stack address is fabricated.
     * The block-transfer class itself executes now
     * (tests/test_guest_interp.c). */
    CHECK(dq_bus_write32(&bus, 0x02000800u, 0xE8900000u));
    CHECK(!dq_runtime_enter_interpreted(&rt, &it, 0x02000800u, 64u));
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);
    CHECK_EQ_INT(rt.fault_pc, 0x02000800u);
    CHECK_EQ_STR(rt.fault_detail, "block-transfer");
    CHECK_EQ_INT(it.executed, 0u);
}

TEST_CASE(test_runtime_interpreted_without_bank) {
    /* The fallback exists for a body no bank covers: a runtime with no
     * registered bank must interpret instead of returning early with no
     * fault (the 2026-12-05 console packet: fault=none, executed=0). */
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    dq_interp it;
    memset(g_ram, 0, sizeof g_ram);
    CHECK(dq_bus_init(&bus, g_ram, sizeof g_ram, 0x02000000u));
    dq_ds_io_init(&g_interp_io);
    CHECK_EQ_INT(dq_ds_io_attach(&g_interp_io, &bus), DQ_DS_IO_REGION_COUNT);
    CHECK(dq_cpu_init(&cpu));
    CHECK(dq_runtime_init(&rt, &cpu, &bus));
    CHECK(rt.bank == NULL);
    CHECK(dq_interp_init(&it, &cpu, &bus));
    it.stop_pc = 0xFFFFFFFFu;
    CHECK(dq_bus_write32(&bus, 0x02000800u, 0xEE110F10u)); /* mrc p15 */

    CHECK(!dq_runtime_enter_interpreted(&rt, &it, 0x02000800u, 8u));
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);
    CHECK_EQ_INT(rt.fault_pc, 0x02000800u);
    CHECK_EQ_STR(rt.fault_detail, "coprocessor");
    CHECK_EQ_INT(it.executed, 0u);
}

TEST_CASE(test_runtime_interpreted_hands_off_to_bank) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    dq_interp it;
    setup_interpreted(&rt, &bus, &cpu, &it);

    /* b 0x02000010, which the synthetic bank covers: the run ends in
     * generated code with no fault. */
    CHECK(dq_bus_write32(&bus, 0x02000800u, 0xEAFFFE02u));
    g_calls = 0;
    CHECK(dq_runtime_enter_interpreted(&rt, &it, 0x02000800u, 64u));
    CHECK_EQ_INT(g_calls, 1u);
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE);
    CHECK_EQ_INT(rt.dispatches, 1u);
    CHECK_EQ_INT(it.executed, 1u);
    CHECK_EQ_INT(cpu.r[15], 0x02000010u);
}

TEST_CASE(test_runtime_interpreted_refusals) {
    dq_runtime rt;
    dq_bus bus;
    dq_guest_cpu cpu;
    dq_interp it;
    setup_interpreted(&rt, &bus, &cpu, &it);

    CHECK(!dq_runtime_enter_interpreted(&rt, &it, 0x02000800u, 0u));
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_NONE); /* refused, untouched */

    CHECK(!dq_runtime_enter_interpreted(&rt, &it, 0x02000801u, 8u));
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(rt.fault_detail, "thumb");

    /* The interpreter must be bound to this runtime's own CPU and bus. */
    static uint32_t other_ram[16];
    dq_bus other_bus;
    dq_interp other;
    memset(other_ram, 0, sizeof other_ram);
    CHECK(dq_bus_init(&other_bus, other_ram, sizeof other_ram, 0x03000000u));
    CHECK(dq_interp_init(&other, &cpu, &other_bus));
    CHECK(!dq_runtime_enter_interpreted(&rt, &other, 0x02000800u, 8u));

    /* An exhausted budget ends the slice as a stop, not a silent success. */
    setup_interpreted(&rt, &bus, &cpu, &it);
    CHECK(dq_bus_write32(&bus, 0x02000800u, 0xEAFFFFFEu)); /* b -2: spin */
    CHECK(!dq_runtime_enter_interpreted(&rt, &it, 0x02000800u, 5u));
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_STOP);
    CHECK_EQ_STR(rt.fault_detail, "budget");
    CHECK_EQ_INT(it.executed, 5u);

    /* The stop PC is the caller's edge, not a fault. */
    setup_interpreted(&rt, &bus, &cpu, &it);
    it.stop_pc = 0x02000804u;
    CHECK(dq_bus_write32(&bus, 0x02000800u, 0xE3A0C301u));
    CHECK(!dq_runtime_enter_interpreted(&rt, &it, 0x02000800u, 8u));
    CHECK_EQ_INT(rt.fault, DQ_RUNTIME_FAULT_STOP);
    CHECK_EQ_STR(rt.fault_detail, "stop");
    CHECK_EQ_INT(rt.fault_pc, 0x02000804u);
    CHECK_EQ_INT(it.executed, 1u);
}

void test_generated_runtime_all(void);
void test_generated_runtime_all(void) {
    test_runtime_init_and_registration();
    test_runtime_dispatch_and_exchange();
    test_runtime_two_banks_dispatch();
    test_bank_hits_follow_unregister();
    test_runtime_bank_registry_full();
    test_runtime_requires_bank();
    test_runtime_return_stack();
    test_runtime_return_stack_overflow();
    test_runtime_bus_fault();
    test_runtime_budget_and_stop();
    test_runtime_active_cpu_and_flags();
    test_runtime_psr_and_coprocessor();
    test_bank_spsr_and_user_regs();
    test_abi_link_slots_dispatch_literally();
    test_abi_call_stack_and_cancel();
    test_abi_unknown_dispatch_records_fault();
    test_abi_slice_yield_is_budget_driven();
    test_runtime_interpreted_reset_entry();
    test_runtime_interpreted_without_bank();
    test_runtime_interpreted_stack_block();
    test_runtime_interpreted_hands_off_to_bank();
    test_runtime_interpreted_refusals();
}
