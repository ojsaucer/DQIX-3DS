/* Target-side game runtime tests. No generated bank and no game data: a
 * synthetic lookup callback stands in for the emitted dispatch table, so the
 * storage ownership, RAM window, reset contract and bank wiring are checked
 * here while tools/m2/replay.cpp covers real generated code. */
#include "harness.h"

#include "dqix3ds/game_runtime.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* The exported symbol a generated bank links against. Declaring it here is the
 * point of the test: the module must define exactly this object, not a wrapper
 * or a copy behind an accessor. */
extern dq_guest_cpu g_cpu;

static unsigned g_calls;

static void fake_entry(void) { g_calls++; }

static bool fake_lookup(void *context, uint32_t addr, unsigned thumb,
                        void (**out_fn)(void)) {
    (void)context;
    if (addr == 0x02000100u && thumb == 0u) {
        *out_fn = fake_entry;
        return true;
    }
    return false;
}

static const dq_generated_bank g_fake_bank = {
    "synthetic", fake_lookup, NULL, 1u,
};

/* Runs first: every entry point must refuse to work before init. */
TEST_CASE(test_game_runtime_rejects_before_init) {
    uint8_t image[4] = {1, 2, 3, 4};

    CHECK(!dq_game_runtime_is_ready());
    CHECK(dq_game_runtime_cpu() == NULL);
    CHECK(dq_game_runtime_bus() == NULL);
    CHECK(dq_game_runtime_state() == NULL);

    CHECK(!dq_game_runtime_reset());
    CHECK(!dq_game_runtime_register_bank(&g_fake_bank));
    CHECK(!dq_game_runtime_unregister_bank());
    CHECK(!dq_game_runtime_load_image(image, sizeof image));
    CHECK(!dq_game_runtime_enter(0x02000100u));
}

TEST_CASE(test_game_runtime_owns_one_cpu_object) {
    CHECK(dq_game_runtime_init());
    CHECK(dq_game_runtime_init()); /* idempotent: keeps the same storage */
    CHECK(dq_game_runtime_is_ready());

    /* One object, not a copy behind an accessor. */
    CHECK(dq_game_runtime_cpu() == &g_cpu);
    CHECK(dq_game_runtime_cpu() == dq_cpu_bind(&g_cpu));
    CHECK((void *)dq_game_runtime_cpu() == (void *)&g_cpu);

    /* The ABI the generated bank assumes, checked on the definition itself. */
    CHECK_EQ_INT(sizeof g_cpu, DQ_CPU_ABI_BYTES);
    CHECK_EQ_INT(sizeof g_cpu, 180u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, r), 0x00u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, cpsr), 0x40u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, banked_sp), 0x44u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, banked_lr), 0x5cu);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, banked_spsr), 0x74u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, r8_12_user), 0x8cu);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, r8_12_fiq), 0xa0u);

    /* The owned bus is the 4 MiB main-RAM window. */
    dq_bus *bus = dq_game_runtime_bus();
    CHECK(bus != NULL);
    CHECK_EQ_INT(bus->ram_base, DQ_GAME_RAM_BASE);
    CHECK_EQ_INT(bus->ram_size, DQ_GAME_RAM_SIZE);
    CHECK_EQ_INT(bus->io_count, 0u);
    CHECK_EQ_INT(DQ_GAME_RAM_SIZE, 0x00400000u);
    CHECK_EQ_INT(DQ_GAME_RAM_BASE, 0x02000000u);
}

TEST_CASE(test_game_runtime_reset_contract) {
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    CHECK(cpu != NULL);

    /* Dirty the CPU, then require reset to restore the guest reset contract. */
    CHECK(dq_cpu_set_reg(cpu, 0u, 0x12345678u));
    CHECK(dq_cpu_set_reg(cpu, 13u, 0x022FFF00u));
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000800u));
    CHECK(dq_cpu_set_cpsr(cpu, DQ_CPU_MODE_USER));

    CHECK(dq_game_runtime_reset());
    CHECK_EQ_INT(cpu->cpsr, DQ_CPU_CPSR_RESET);
    CHECK_EQ_INT(cpu->cpsr, 0x000000D3u);
    CHECK_EQ_INT(dq_cpu_get_mode(cpu), DQ_CPU_MODE_SUPERVISOR);
    for (unsigned i = 0; i < DQ_CPU_REGISTER_COUNT; ++i) {
        CHECK_EQ_INT(cpu->r[i], 0u);
    }

    dq_runtime *rt = dq_game_runtime_state();
    CHECK(rt != NULL);
    CHECK_EQ_INT(rt->return_depth, 0u);
    CHECK_EQ_INT(rt->fault, DQ_RUNTIME_FAULT_NONE);
    CHECK(!dq_runtime_stopped(rt));
}

TEST_CASE(test_game_runtime_ram_window) {
    dq_bus *bus = dq_game_runtime_bus();
    CHECK(bus != NULL);

    CHECK(dq_bus_write8(bus, DQ_GAME_RAM_BASE + 0x10u, 0xA5u));
    uint8_t byte = 0u;
    CHECK(dq_bus_read8(bus, DQ_GAME_RAM_BASE + 0x10u, &byte));
    CHECK_EQ_INT(byte, 0xA5u);

    /* Outside the window: faults, no fabricated value, RAM untouched. */
    const uint32_t faults = bus->fault_count;
    uint8_t before = byte;
    CHECK(!dq_bus_read8(bus, DQ_GAME_RAM_BASE - 1u, &byte));
    CHECK(!dq_bus_read8(bus, DQ_GAME_RAM_BASE + DQ_GAME_RAM_SIZE, &byte));
    CHECK_EQ_INT(byte, before);
    CHECK(bus->fault_count >= faults + 2u);
}

TEST_CASE(test_game_runtime_image_load) {
    dq_bus *bus = dq_game_runtime_bus();
    const uint8_t image[4] = {0x11u, 0x22u, 0x33u, 0x44u};

    CHECK(!dq_game_runtime_load_image(NULL, 4u));
    CHECK(!dq_game_runtime_load_image(image, 0u));
    CHECK(!dq_game_runtime_load_image(image, DQ_GAME_RAM_SIZE + 1u));

    CHECK(dq_game_runtime_load_image(image, sizeof image));
    uint32_t word = 0u;
    CHECK(dq_bus_read32(bus, DQ_GAME_RAM_BASE, &word));
    CHECK_EQ_INT(word, 0x44332211u);

    /* Bytes past the image stay defined (init zero-filled them; load writes
     * only `size`). */
    uint8_t after = 0xFFu;
    CHECK(dq_bus_read8(bus, DQ_GAME_RAM_BASE + sizeof image, &after));
    CHECK_EQ_INT(after, 0u);
}

TEST_CASE(test_game_runtime_bank_and_entry) {
    dq_runtime *rt = dq_game_runtime_state();
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    CHECK(rt != NULL);
    CHECK(cpu != NULL);

    /* No bank yet: entry refuses rather than inventing a target. */
    CHECK(!dq_game_runtime_enter(0x02000100u));

    CHECK(!dq_game_runtime_register_bank(NULL));
    CHECK(dq_game_runtime_register_bank(&g_fake_bank));
    CHECK(!dq_game_runtime_register_bank(&g_fake_bank)); /* one bank only */

    g_calls = 0;
    CHECK(dq_game_runtime_reset());
    CHECK(dq_game_runtime_enter(0x02000100u));
    CHECK_EQ_INT(g_calls, 1u);
    CHECK_EQ_INT(cpu->r[15], 0x02000100u);
    CHECK_EQ_INT(rt->dispatches, 1u);
    CHECK_EQ_INT(rt->exchanges, 1u);
    CHECK(dq_runtime_active() == rt); /* the owned runtime drives the helpers */

    /* A miss is visible and stops the slice; no silent return. */
    g_calls = 0;
    CHECK(!dq_game_runtime_enter(0x02000200u));
    CHECK_EQ_INT(g_calls, 0u);
    CHECK_EQ_INT(rt->fault, DQ_RUNTIME_FAULT_DISPATCH);
    CHECK_EQ_INT(rt->fault_pc, 0x02000200u);
    CHECK(dq_runtime_stopped(rt));

    /* Reset clears the fault, hands the active slot back and keeps the bank. */
    CHECK(dq_game_runtime_reset());
    CHECK_EQ_INT(rt->fault, DQ_RUNTIME_FAULT_NONE);
    CHECK(rt->bank == &g_fake_bank);
    CHECK(dq_runtime_active() != rt);
}

void test_game_runtime_all(void);
void test_game_runtime_all(void) {
    test_game_runtime_rejects_before_init();
    test_game_runtime_owns_one_cpu_object();
    test_game_runtime_reset_contract();
    test_game_runtime_ram_window();
    test_game_runtime_image_load();
    test_game_runtime_bank_and_entry();
}
