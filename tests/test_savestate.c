#include "harness.h"

#include <stdint.h>
#include <string.h>

#include "dqix3ds/crc32.h"
#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/memory.h"
#include "dqix3ds/savestate.h"

static bool no_lookup(void *context, uint32_t addr, unsigned thumb,
                      void (**out_fn)(void)) {
    (void)context;
    (void)addr;
    (void)thumb;
    (void)out_fn;
    return false;
}

static const dq_generated_bank s_arm9 = {"arm9", no_lookup, NULL, 4};
static const dq_generated_bank s_ovl = {"ovl", no_lookup, NULL, 2};

/* A bank id one byte past the format's maximum, so the writer must refuse
 * rather than cut it. */
static const dq_generated_bank s_long = {
    "0123456789abcdef0123456789abcdefX", no_lookup, NULL, 1};

static uint8_t s_ram[256];

static void make_runtime(dq_runtime *rt, dq_guest_cpu *cpu, dq_bus *bus) {
    CHECK(dq_bus_init(bus, s_ram, sizeof s_ram, 0x02000000u));
    CHECK(dq_cpu_init(cpu));
    CHECK(dq_runtime_init(rt, cpu, bus));
}

static void fill_cpu(dq_guest_cpu *cpu) {
    for (unsigned i = 0; i < DQ_CPU_REGISTER_COUNT; i++) {
        cpu->r[i] = 0x11110000u + i;
    }
    cpu->cpsr = DQ_CPU_CPSR_RESET | DQ_CPSR_N_BIT | DQ_CPSR_C_BIT;
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++) {
        cpu->banked_sp[i] = 0x22220000u + i;
        cpu->banked_lr[i] = 0x33330000u + i;
        cpu->banked_spsr[i] = 0x44440000u + i;
    }
    for (unsigned i = 0; i < 5; i++) {
        cpu->r8_12_user[i] = 0x55550000u + i;
        cpu->r8_12_fiq[i] = 0x66660000u + i;
    }
}

static void check_cpu_equal(const dq_guest_cpu *a, const dq_guest_cpu *b) {
    for (unsigned i = 0; i < DQ_CPU_REGISTER_COUNT; i++) {
        CHECK_EQ_INT(a->r[i], b->r[i]);
    }
    CHECK_EQ_INT(a->cpsr, b->cpsr);
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++) {
        CHECK_EQ_INT(a->banked_sp[i], b->banked_sp[i]);
        CHECK_EQ_INT(a->banked_lr[i], b->banked_lr[i]);
        CHECK_EQ_INT(a->banked_spsr[i], b->banked_spsr[i]);
    }
    for (unsigned i = 0; i < 5; i++) {
        CHECK_EQ_INT(a->r8_12_user[i], b->r8_12_user[i]);
        CHECK_EQ_INT(a->r8_12_fiq[i], b->r8_12_fiq[i]);
    }
}

/* Recomputes the header CRC after a test edit, so a state refusal can be
 * tested without also tripping the integrity check. */
static void refresh_crc(uint8_t *blob) {
    const uint32_t payload = (uint32_t)blob[0x18] |
                             ((uint32_t)blob[0x19] << 8) |
                             ((uint32_t)blob[0x1a] << 16) |
                             ((uint32_t)blob[0x1b] << 24);
    uint32_t crc = dq_crc32(blob, 0x20u);
    crc = dq_crc32_update(crc, blob + DQ_SAVESTATE_HEADER_BYTES, payload);
    blob[0x20] = (uint8_t)crc;
    blob[0x21] = (uint8_t)(crc >> 8);
    blob[0x22] = (uint8_t)(crc >> 16);
    blob[0x23] = (uint8_t)(crc >> 24);
}

static void put_u32_at(uint8_t *blob, size_t offset, uint32_t value) {
    blob[offset + 0] = (uint8_t)value;
    blob[offset + 1] = (uint8_t)(value >> 8);
    blob[offset + 2] = (uint8_t)(value >> 16);
    blob[offset + 3] = (uint8_t)(value >> 24);
}

TEST_CASE(test_savestate_round_trip) {
    dq_runtime rt;
    dq_guest_cpu cpu;
    dq_bus bus;
    make_runtime(&rt, &cpu, &bus);
    CHECK(dq_runtime_register_bank(&rt, &s_arm9));
    CHECK(dq_runtime_register_bank(&rt, &s_ovl));
    CHECK(dq_runtime_select_bank(&rt, "ovl"));
    fill_cpu(&cpu);
    rt.return_stack[0] = 0x02000100u;
    rt.return_stack[1] = 0x021D8A40u;
    rt.return_stack[2] = 0x02000804u;
    rt.return_depth = 3;

    const size_t needed = dq_savestate_size(&rt);
    CHECK_EQ_INT(needed, DQ_SAVESTATE_HEADER_BYTES + DQ_CPU_ABI_BYTES + 12 + 3);
    static uint8_t blob[512];
    size_t written = 0;
    CHECK_EQ_INT(dq_savestate_write(&rt, blob, sizeof blob, &written),
                 DQ_SAVESTATE_OK);
    CHECK_EQ_INT(written, needed);
    CHECK(memcmp(blob, "DQSS", 4) == 0);

    dq_runtime restored;
    dq_guest_cpu restored_cpu;
    dq_bus restored_bus;
    make_runtime(&restored, &restored_cpu, &restored_bus);
    CHECK(dq_runtime_register_bank(&restored, &s_arm9));
    CHECK(dq_runtime_register_bank(&restored, &s_ovl));
    CHECK(dq_runtime_select_bank(&restored, "arm9"));
    CHECK_EQ_INT(dq_savestate_read(&restored, blob, written),
                 DQ_SAVESTATE_OK);
    check_cpu_equal(&cpu, &restored_cpu);
    CHECK_EQ_INT(restored.return_depth, 3);
    CHECK_EQ_INT(restored.return_stack[0], 0x02000100u);
    CHECK_EQ_INT(restored.return_stack[1], 0x021D8A40u);
    CHECK_EQ_INT(restored.return_stack[2], 0x02000804u);
    CHECK(restored.bank == &s_ovl);

    /* Deterministic: the same state writes the same bytes. */
    static uint8_t again[512];
    size_t again_written = 0;
    CHECK_EQ_INT(dq_savestate_write(&restored, again, sizeof again,
                                    &again_written),
                 DQ_SAVESTATE_OK);
    CHECK_EQ_INT(again_written, written);
    CHECK(memcmp(blob, again, written) == 0);
}

TEST_CASE(test_savestate_refusals_leave_state) {
    dq_runtime rt;
    dq_guest_cpu cpu;
    dq_bus bus;
    make_runtime(&rt, &cpu, &bus);
    CHECK(dq_runtime_register_bank(&rt, &s_arm9));
    fill_cpu(&cpu);
    rt.return_stack[0] = 0x02000100u;
    rt.return_depth = 1;

    static uint8_t blob[512];
    size_t written = 0;
    CHECK_EQ_INT(dq_savestate_write(&rt, blob, sizeof blob, &written),
                 DQ_SAVESTATE_OK);

    static uint8_t small[512];
    memset(small, 0xAA, sizeof small);
    size_t needed = 0;
    CHECK_EQ_INT(dq_savestate_write(&rt, small, written - 1, &needed),
                 DQ_SAVESTATE_OUTPUT_TOO_SMALL);
    CHECK_EQ_INT(needed, written);
    CHECK_EQ_INT(small[0], 0xAA);

    CHECK_EQ_INT(dq_savestate_write(NULL, blob, sizeof blob, &written),
                 DQ_SAVESTATE_NULL_RUNTIME);
    CHECK_EQ_INT(dq_savestate_write(&rt, NULL, 0, &written),
                 DQ_SAVESTATE_NULL_OUTPUT);
    CHECK_EQ_INT(dq_savestate_write(&rt, blob, sizeof blob, NULL),
                 DQ_SAVESTATE_OK);

    /* A CPU in no legal ARM mode is refused, and reads back as invalid. */
    dq_runtime broken;
    dq_guest_cpu broken_cpu;
    dq_bus broken_bus;
    make_runtime(&broken, &broken_cpu, &broken_bus);
    broken_cpu.cpsr = 0;
    CHECK_EQ_INT(dq_savestate_size(&broken), 0);
    CHECK_EQ_INT(dq_savestate_write(&broken, small, sizeof small, NULL),
                 DQ_SAVESTATE_UNINITIALIZED_CPU);

    /* State refusals never change the runtime they read into. */
    dq_runtime target;
    dq_guest_cpu target_cpu;
    dq_bus target_bus;
    make_runtime(&target, &target_cpu, &target_bus);
    CHECK(dq_runtime_register_bank(&target, &s_arm9));
    const uint32_t target_cpsr = target_cpu.cpsr;
    const uint32_t target_r0 = target_cpu.r[0];
    const uint32_t target_depth = target.return_depth;
    CHECK_EQ_INT(dq_savestate_read(NULL, blob, written),
                 DQ_SAVESTATE_NULL_RUNTIME);
    CHECK_EQ_INT(dq_savestate_read(&target, NULL, written),
                 DQ_SAVESTATE_NULL_OUTPUT);
    CHECK_EQ_INT(dq_savestate_read(&target, blob, 4),
                 DQ_SAVESTATE_BAD_SIZE);
    CHECK_EQ_INT(target_cpu.cpsr, target_cpsr);
    CHECK_EQ_INT(target_cpu.r[0], target_r0);
    CHECK_EQ_INT(target.return_depth, target_depth);
}

TEST_CASE(test_savestate_format_refusals) {
    dq_runtime rt;
    dq_guest_cpu cpu;
    dq_bus bus;
    make_runtime(&rt, &cpu, &bus);
    CHECK(dq_runtime_register_bank(&rt, &s_arm9));
    fill_cpu(&cpu);
    rt.return_depth = 1;
    rt.return_stack[0] = 0x02000100u;

    static uint8_t good[512];
    size_t written = 0;
    CHECK_EQ_INT(dq_savestate_write(&rt, good, sizeof good, &written),
                 DQ_SAVESTATE_OK);

    dq_runtime target;
    dq_guest_cpu target_cpu;
    dq_bus target_bus;
    make_runtime(&target, &target_cpu, &target_bus);
    CHECK(dq_runtime_register_bank(&target, &s_arm9));

    static uint8_t blob[512];
    memcpy(blob, good, written);

    blob[0] = 'X';
    CHECK_EQ_INT(dq_savestate_read(&target, blob, written),
                 DQ_SAVESTATE_BAD_MAGIC);

    memcpy(blob, good, written);
    put_u32_at(blob, 0x04u, DQ_SAVESTATE_VERSION + 1u);
    CHECK_EQ_INT(dq_savestate_read(&target, blob, written),
                 DQ_SAVESTATE_BAD_VERSION);

    memcpy(blob, good, written);
    put_u32_at(blob, 0x08u, DQ_SAVESTATE_FLAGS | 2u);
    CHECK_EQ_INT(dq_savestate_read(&target, blob, written),
                 DQ_SAVESTATE_BAD_FLAGS);

    memcpy(blob, good, written);
    put_u32_at(blob, 0x0cu, DQ_CPU_ABI_BYTES + 4u);
    CHECK_EQ_INT(dq_savestate_read(&target, blob, written),
                 DQ_SAVESTATE_BAD_SIZE);

    memcpy(blob, good, written);
    put_u32_at(blob, 0x10u, DQ_RUNTIME_RETURN_STACK_DEPTH + 1u);
    CHECK_EQ_INT(dq_savestate_read(&target, blob, written),
                 DQ_SAVESTATE_BAD_SIZE);

    memcpy(blob, good, written);
    CHECK_EQ_INT(dq_savestate_read(&target, blob, written - 1),
                 DQ_SAVESTATE_TRUNCATED);
    blob[written] = 0;
    CHECK_EQ_INT(dq_savestate_read(&target, blob, written + 1),
                 DQ_SAVESTATE_TRAILING);

    /* A payload byte flip must fail the CRC. */
    memcpy(blob, good, written);
    blob[DQ_SAVESTATE_HEADER_BYTES + DQ_CPU_ABI_BYTES] ^= 0xFFu;
    CHECK_EQ_INT(dq_savestate_read(&target, blob, written),
                 DQ_SAVESTATE_BAD_CRC);

    /* A legal CRC over an illegal CPSR mode is a state refusal. */
    memcpy(blob, good, written);
    put_u32_at(blob, DQ_SAVESTATE_HEADER_BYTES + 16 * 4u, 0u);
    refresh_crc(blob);
    const uint32_t before = target_cpu.cpsr;
    CHECK_EQ_INT(dq_savestate_read(&target, blob, written),
                 DQ_SAVESTATE_BAD_CPU_STATE);
    CHECK_EQ_INT(target_cpu.cpsr, before);

    /* A stored bank id this runtime does not have is refused by name: the
     * blob is saved with `ovl` active, and the target knows only `arm9`. */
    dq_runtime with_ovl;
    dq_guest_cpu ovl_cpu;
    dq_bus ovl_bus;
    make_runtime(&with_ovl, &ovl_cpu, &ovl_bus);
    CHECK(dq_runtime_register_bank(&with_ovl, &s_arm9));
    CHECK(dq_runtime_register_bank(&with_ovl, &s_ovl));
    CHECK(dq_runtime_select_bank(&with_ovl, "ovl"));
    fill_cpu(&ovl_cpu);
    with_ovl.return_depth = 0;
    static uint8_t ovl_blob[512];
    size_t ovl_written = 0;
    CHECK_EQ_INT(dq_savestate_write(&with_ovl, ovl_blob, sizeof ovl_blob,
                                    &ovl_written),
                 DQ_SAVESTATE_OK);
    const uint32_t before_unknown = target_cpu.cpsr;
    CHECK_EQ_INT(dq_savestate_read(&target, ovl_blob, ovl_written),
                 DQ_SAVESTATE_UNKNOWN_BANK);
    CHECK_EQ_INT(target_cpu.cpsr, before_unknown);
    CHECK_EQ_INT(target.return_depth, 0);
}

TEST_CASE(test_savestate_no_active_bank) {
    dq_runtime rt;
    dq_guest_cpu cpu;
    dq_bus bus;
    make_runtime(&rt, &cpu, &bus);
    CHECK(dq_runtime_register_bank(&rt, &s_arm9));
    CHECK(dq_runtime_select_bank(&rt, "arm9"));
    dq_runtime_unregister_bank(&rt);
    CHECK(rt.bank == NULL);
    CHECK(dq_runtime_register_bank(&rt, &s_ovl));
    CHECK(dq_runtime_select_bank(&rt, "ovl"));
    dq_runtime_unregister_bank(&rt);
    CHECK(rt.bank == NULL);
    CHECK_EQ_INT(dq_runtime_bank_count(&rt), 0);

    fill_cpu(&cpu);
    rt.return_depth = 0;
    const size_t needed = dq_savestate_size(&rt);
    CHECK_EQ_INT(needed, DQ_SAVESTATE_HEADER_BYTES + DQ_CPU_ABI_BYTES);
    static uint8_t blob[256];
    size_t written = 0;
    CHECK_EQ_INT(dq_savestate_write(&rt, blob, sizeof blob, &written),
                 DQ_SAVESTATE_OK);

    dq_runtime restored;
    dq_guest_cpu restored_cpu;
    dq_bus restored_bus;
    make_runtime(&restored, &restored_cpu, &restored_bus);
    CHECK(dq_runtime_register_bank(&restored, &s_ovl));
    CHECK(restored.bank == &s_ovl);
    CHECK_EQ_INT(dq_savestate_read(&restored, blob, written),
                 DQ_SAVESTATE_OK);
    CHECK(restored.bank == NULL);
    CHECK_EQ_INT(dq_runtime_bank_count(&restored), 1);
    check_cpu_equal(&cpu, &restored_cpu);
}

TEST_CASE(test_savestate_bank_id_limit) {
    dq_runtime rt;
    dq_guest_cpu cpu;
    dq_bus bus;
    make_runtime(&rt, &cpu, &bus);
    CHECK(dq_runtime_register_bank(&rt, &s_long));
    fill_cpu(&cpu);
    CHECK_EQ_INT(dq_savestate_size(&rt), 0);
    static uint8_t blob[512];
    memset(blob, 0xAA, sizeof blob);
    CHECK_EQ_INT(dq_savestate_write(&rt, blob, sizeof blob, NULL),
                 DQ_SAVESTATE_BANK_ID_LONG);
    CHECK_EQ_INT(blob[0], 0xAA);
}

TEST_CASE(test_savestate_deep_stack) {
    dq_runtime rt;
    dq_guest_cpu cpu;
    dq_bus bus;
    make_runtime(&rt, &cpu, &bus);
    rt.return_depth = 0;
    for (unsigned i = 0; i < DQ_RUNTIME_RETURN_STACK_DEPTH; i++) {
        rt.return_stack[i] = 0x02000000u + i * 4u;
    }
    rt.return_depth = DQ_RUNTIME_RETURN_STACK_DEPTH;
    const size_t needed = dq_savestate_size(&rt);
    CHECK_EQ_INT(needed, DQ_SAVESTATE_HEADER_BYTES + DQ_CPU_ABI_BYTES +
                             DQ_RUNTIME_RETURN_STACK_DEPTH * 4u);
    static uint8_t blob[DQ_SAVESTATE_HEADER_BYTES + DQ_CPU_ABI_BYTES +
                        DQ_RUNTIME_RETURN_STACK_DEPTH * 4u];
    size_t written = 0;
    CHECK_EQ_INT(dq_savestate_write(&rt, blob, sizeof blob, &written),
                 DQ_SAVESTATE_OK);

    dq_runtime restored;
    dq_guest_cpu restored_cpu;
    dq_bus restored_bus;
    make_runtime(&restored, &restored_cpu, &restored_bus);
    CHECK_EQ_INT(dq_savestate_read(&restored, blob, written),
                 DQ_SAVESTATE_OK);
    CHECK_EQ_INT(restored.return_depth, DQ_RUNTIME_RETURN_STACK_DEPTH);
    CHECK_EQ_INT(restored.return_stack[0], 0x02000000u);
    CHECK_EQ_INT(restored.return_stack[DQ_RUNTIME_RETURN_STACK_DEPTH - 1],
                 0x02000000u + (DQ_RUNTIME_RETURN_STACK_DEPTH - 1) * 4u);

    /* One deeper than the fixed stack is refused, not clamped. */
    rt.return_depth = DQ_RUNTIME_RETURN_STACK_DEPTH + 1;
    CHECK_EQ_INT(dq_savestate_size(&rt), 0);
    CHECK_EQ_INT(dq_savestate_write(&rt, blob, sizeof blob, NULL),
                 DQ_SAVESTATE_BAD_SIZE);
}

TEST_CASE(test_savestate_result_names) {
    const char *names[] = {
        "ok", "null-runtime", "null-output", "output-too-small",
        "uninitialized-cpu", "bank-id-long", "bad-size", "bad-magic",
        "bad-version", "bad-flags", "truncated", "trailing", "bad-crc",
        "bad-cpu-state", "unknown-bank",
    };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
        CHECK_EQ_STR(dq_savestate_result_str((dq_savestate_result)i),
                     names[i]);
    }
    CHECK_EQ_STR(dq_savestate_result_str((dq_savestate_result)99), "unknown");
}

void test_savestate_all(void);
void test_savestate_all(void) {
    test_savestate_round_trip();
    test_savestate_refusals_leave_state();
    test_savestate_format_refusals();
    test_savestate_no_active_bank();
    test_savestate_bank_id_limit();
    test_savestate_deep_stack();
    test_savestate_result_names();
}
