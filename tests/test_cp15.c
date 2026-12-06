/* CP15 resolver tests (CTR-123). Synthetic fixtures only: no game bytes, no
 * console, and no 3DS register value -- the control-register value below is a
 * test configuration, labelled as such, not a claim about the device.
 *
 * What they pin: with no resolver installed both callers behave exactly as
 * before (the interpreter's refusal names "coprocessor" with the old
 * `fault_pc`, and the generated helper keeps its CRn 7 no-op and its
 * `DQ_RUNTIME_FAULT_UNIMPLEMENTED` for every other CP15 access); with one
 * registered, the interpreter executes the transfer, and the helper asks the
 * same resolver.
 */
#include "harness.h"

#include <stdint.h>
#include <string.h>

#include "dqix3ds/cp15.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_interp.h"
#include "dqix3ds/runtime_abi.h"

#define BASE 0x02000000u
#define ENTRY 0x02000AB0u
/* A test-configured control-register value. It is NOT a 3DS value (that is
 * OA-019's data); it only proves the resolver's value reaches Rd. */
#define TEST_CONTROL 0x00054078u

static uint8_t s_ram[0x1000];
static dq_bus s_bus;
static dq_guest_cpu s_cpu;
static dq_interp s_interp;
static dq_runtime s_rt;

static unsigned g_calls;
static uint32_t g_written;

static dq_cp15_result sample(void *context, const dq_cp15_access *access,
                             uint32_t *value, const char **detail) {
    (void)context;
    g_calls++;
    if (access->cp != 15u) {
        *detail = "test-coprocessor";
        return DQ_CP15_REFUSED;
    }
    if (access->crn == 7u) {
        /* The resolver's documented CRn 7 no-op. */
        *value = 0u;
        return DQ_CP15_OK;
    }
    if (access->crn == 1u && access->op1 == 0u && access->op2 == 0u) {
        if (access->kind == DQ_CP15_READ) {
            *value = TEST_CONTROL;
            return DQ_CP15_OK;
        }
        g_written = *value;
        return DQ_CP15_OK;
    }
    *detail = "test-refused";
    return DQ_CP15_REFUSED;
}

static const dq_cp15_resolver g_sample = {"test-sample", sample, NULL};

/* A write handler that records the write and changes nothing (CTR-129). Its
 * recorded value is a test configuration, never a 3DS value. */
static unsigned g_records;
static uint32_t g_recorded_value;

static dq_cp15_result recorder(void *context, const dq_cp15_access *access,
                               uint32_t value, const char **detail) {
    (void)context;
    g_records++;
    if (access->kind != DQ_CP15_WRITE) {
        *detail = "test-record-kind";
        return DQ_CP15_REFUSED;
    }
    if (access->crn == 6u && access->op1 == 0u && access->crm == 0u &&
        access->op2 == 0u) {
        g_recorded_value = value;
        return DQ_CP15_OK;
    }
    *detail = "test-record-refused";
    return DQ_CP15_REFUSED;
}

static const dq_cp15_writer g_recorder = {"test-recorder", recorder, NULL};

/* A synthetic bank (no rows) only satisfies the runtime's registration gate so
 * `dq_runtime_enter` binds the active runtime; no generated code runs. */
static void fake_arm(void) {}

static bool fake_lookup(void *context, uint32_t addr, unsigned thumb,
                        void (**out_fn)(void)) {
    (void)context;
    if (addr == ENTRY && thumb == 0u) {
        *out_fn = fake_arm;
        return true;
    }
    return false;
}

static const dq_generated_bank g_bank = {"test-bank", fake_lookup, NULL, 1u};

static void runtime_setup(void) {
    CHECK(dq_runtime_init(&s_rt, &s_cpu, &s_bus));
    CHECK(dq_runtime_register_bank(&s_rt, &g_bank));
    CHECK(dq_runtime_enter(&s_rt, ENTRY));
    CHECK(dq_runtime_active() == &s_rt);
}

static void fixture(void) {
    dq_cp15_unregister();
    dq_cp15_unregister_writer();
    g_calls = 0;
    g_written = 0;
    g_records = 0;
    g_recorded_value = 0u;
    memset(s_ram, 0, sizeof s_ram);
    CHECK(dq_bus_init(&s_bus, s_ram, sizeof s_ram, BASE));
    CHECK(dq_cpu_init(&s_cpu));
    s_cpu.r[15] = ENTRY;
    CHECK(dq_interp_init(&s_interp, &s_cpu, &s_bus));
    s_interp.stop_pc = BASE + sizeof s_ram;
}

static void word(uint32_t offset, uint32_t insn) {
    CHECK(dq_bus_write32(&s_bus, ENTRY + offset, insn));
}

TEST_CASE(test_cp15_names) {
    CHECK_EQ_STR(dq_cp15_result_name(DQ_CP15_OK), "ok");
    CHECK_EQ_STR(dq_cp15_result_name(DQ_CP15_REFUSED), "refused");
    CHECK_EQ_STR(dq_cp15_refused_name(), "coprocessor");
}

TEST_CASE(test_cp15_registration) {
    fixture();
    dq_cp15_resolver broken = {"test-broken", NULL, NULL};
    dq_cp15_resolver unnamed = {"", sample, NULL};

    CHECK(!dq_cp15_register(NULL));
    CHECK(!dq_cp15_register(&broken));
    CHECK(!dq_cp15_register(&unnamed));
    CHECK(dq_cp15_resolver_get() == NULL);

    CHECK(dq_cp15_register(&g_sample));
    const dq_cp15_resolver *installed = dq_cp15_resolver_get();
    CHECK(installed != NULL);
    CHECK_EQ_STR(installed->name, "test-sample");
    CHECK(installed->access == sample);
    CHECK(!dq_cp15_register(&g_sample)); /* one resolver at a time */

    dq_cp15_unregister();
    CHECK(dq_cp15_resolver_get() == NULL);
    dq_cp15_unregister(); /* idempotent */
    CHECK(dq_cp15_register(&g_sample));
    dq_cp15_unregister();
}

TEST_CASE(test_cp15_default_refusal) {
    fixture();
    CHECK(dq_cp15_resolver_get() == NULL);

    dq_cp15_access access;
    memset(&access, 0, sizeof access);
    access.kind = DQ_CP15_READ;
    access.cp = 15u;
    access.crn = 1u;
    uint32_t value = 0xDEADBEEFu;
    const char *detail = NULL;
    CHECK_EQ_INT(dq_cp15_read(&access, &value, &detail), DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "coprocessor");
    CHECK_EQ_INT(value, 0xDEADBEEFu); /* a refusal never writes the value */

    access.kind = DQ_CP15_WRITE;
    CHECK_EQ_INT(dq_cp15_write(&access, 1u, &detail), DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "coprocessor");

    /* A missing access or a mismatched kind is named, not guessed. */
    access.kind = DQ_CP15_WRITE;
    CHECK_EQ_INT(dq_cp15_read(&access, &value, &detail), DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "argument");
    CHECK_EQ_INT(dq_cp15_read(NULL, &value, &detail), DQ_CP15_REFUSED);
}

TEST_CASE(test_cp15_resolver_values) {
    fixture();
    CHECK(dq_cp15_register(&g_sample));

    dq_cp15_access access;
    memset(&access, 0, sizeof access);
    access.kind = DQ_CP15_READ;
    access.cp = 15u;
    access.crn = 1u;
    uint32_t value = 0u;
    const char *detail = NULL;
    CHECK_EQ_INT(dq_cp15_read(&access, &value, &detail), DQ_CP15_OK);
    CHECK_EQ_INT(value, TEST_CONTROL);

    access.kind = DQ_CP15_WRITE;
    CHECK_EQ_INT(dq_cp15_write(&access, 0x00000001u, &detail), DQ_CP15_OK);
    CHECK_EQ_INT(g_written, 0x00000001u);

    /* The resolver's CRn 7 no-op. */
    access.kind = DQ_CP15_READ;
    access.crn = 7u;
    value = 0xFFFFFFFFu;
    CHECK_EQ_INT(dq_cp15_read(&access, &value, &detail), DQ_CP15_OK);
    CHECK_EQ_INT(value, 0u);

    /* A resolver refusal keeps its own name and its own value. */
    access.kind = DQ_CP15_READ;
    access.crn = 5u;
    value = 0x12345678u;
    CHECK_EQ_INT(dq_cp15_read(&access, &value, &detail), DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "test-refused");
    CHECK_EQ_INT(value, 0x12345678u);

    /* Another coprocessor number never reaches the resolver. */
    const unsigned calls = g_calls;
    access.cp = 14u;
    access.crn = 1u;
    CHECK_EQ_INT(dq_cp15_read(&access, &value, &detail), DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "coprocessor");
    CHECK_EQ_INT(g_calls, calls);
    dq_cp15_unregister();
}

TEST_CASE(test_cp15_write_handler_registration) {
    fixture();
    dq_cp15_writer broken = {"test-broken-writer", NULL, NULL};
    dq_cp15_writer unnamed = {"", recorder, NULL};

    CHECK(!dq_cp15_register_writer(NULL));
    CHECK(!dq_cp15_register_writer(&broken));
    CHECK(!dq_cp15_register_writer(&unnamed));
    CHECK(dq_cp15_writer_get() == NULL);

    CHECK(dq_cp15_register_writer(&g_recorder));
    const dq_cp15_writer *installed = dq_cp15_writer_get();
    CHECK(installed != NULL);
    CHECK_EQ_STR(installed->name, "test-recorder");
    CHECK(installed->record == recorder);
    CHECK(!dq_cp15_register_writer(&g_recorder)); /* one handler at a time */

    /* A handler and a resolver are independent registrations. */
    CHECK(dq_cp15_resolver_get() == NULL);
    CHECK(dq_cp15_register(&g_sample));
    CHECK(dq_cp15_register_writer(&g_recorder) == false);
    CHECK(dq_cp15_writer_get() != NULL);
    dq_cp15_unregister();
    CHECK(dq_cp15_writer_get() != NULL);

    dq_cp15_unregister_writer();
    CHECK(dq_cp15_writer_get() == NULL);
    dq_cp15_unregister_writer(); /* idempotent */
    CHECK(dq_cp15_register_writer(&g_recorder));
    dq_cp15_unregister_writer();
}

TEST_CASE(test_cp15_write_handler) {
    fixture();
    CHECK(dq_cp15_register_writer(&g_recorder));

    dq_cp15_access access;
    memset(&access, 0, sizeof access);
    access.kind = DQ_CP15_WRITE;
    access.cp = 15u;
    access.crn = 6u;
    const char *detail = NULL;
    CHECK_EQ_INT(dq_cp15_write(&access, 0x0000000Fu, &detail), DQ_CP15_OK);
    CHECK_EQ_INT(g_records, 1);
    CHECK_EQ_INT(g_recorded_value, 0x0000000Fu);

    /* A read never reaches the handler: the app path is unchanged. */
    access.kind = DQ_CP15_READ;
    uint32_t value = 0xDEADBEEFu;
    CHECK_EQ_INT(dq_cp15_read(&access, &value, &detail), DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "coprocessor");
    CHECK_EQ_INT(value, 0xDEADBEEFu);
    CHECK_EQ_INT(g_records, 1);

    /* Another configuration register is the handler's own refusal. */
    access.kind = DQ_CP15_WRITE;
    access.crn = 5u;
    CHECK_EQ_INT(dq_cp15_write(&access, 1u, &detail), DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "test-record-refused");
    CHECK_EQ_INT(g_records, 2);

    /* With the resolver installed the resolver still answers first, and only a
     * refused write reaches the handler. */
    CHECK(dq_cp15_register(&g_sample));
    access.crn = 1u;
    CHECK_EQ_INT(dq_cp15_write(&access, 0x00000001u, &detail), DQ_CP15_OK);
    CHECK_EQ_INT(g_written, 0x00000001u); /* the resolver's path, not the handler */
    CHECK_EQ_INT(g_records, 2);
    access.crn = 6u;
    CHECK_EQ_INT(dq_cp15_write(&access, 0x00000007u, &detail), DQ_CP15_OK);
    CHECK_EQ_INT(g_recorded_value, 0x00000007u);
    CHECK_EQ_INT(g_records, 3);

    /* Without the handler the resolver's refusal is exactly today's. */
    dq_cp15_unregister_writer();
    CHECK_EQ_INT(dq_cp15_write(&access, 0x00000007u, &detail),
                  DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "test-refused");
    dq_cp15_unregister();
}

TEST_CASE(test_cp15_interp_write_handler) {
    fixture();
    CHECK(dq_cp15_register(&g_sample));
    CHECK(dq_cp15_register_writer(&g_recorder));

    /* The reset path's next stop: `mcr p15,0,r0,c6,c0,0` (the DTCM setup). The
     * handler records the test-configured value, so the step executes and the bus
     * and TCM layout stay exactly as they were. */
    word(0, 0xEE060F10u);
    s_cpu.r[0] = 0x0000000Fu; /* the test-configured DTCM value */
    uint8_t ram_before[sizeof s_ram];
    memcpy(ram_before, s_ram, sizeof s_ram);
    const dq_guest_cpu before = s_cpu;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_interp.executed, 1);
    CHECK_EQ_INT(s_cpu.r[15], ENTRY + 4u);
    CHECK_EQ_INT(g_records, 1); /* the resolver refused, then the record */
    CHECK_EQ_INT(g_recorded_value, 0x0000000Fu);
    CHECK_EQ_INT(s_cpu.r[0], before.r[0]);
    CHECK_EQ_INT(s_cpu.cpsr, before.cpsr);
    CHECK(memcmp(s_ram, ram_before, sizeof s_ram) == 0);

    /* Without the handler the same MCR is today's refusal: same class, same PC,
     * nothing executed and no memory changed. */
    dq_cp15_unregister_writer();
    word(4, 0xEE060F10u);
    memcpy(ram_before, s_ram, sizeof s_ram);
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(s_interp.detail, "test-refused");
    CHECK_EQ_INT(s_interp.fault_pc, ENTRY + 4u);
    CHECK_EQ_INT(s_interp.executed, 1);
    CHECK(memcmp(s_ram, ram_before, sizeof s_ram) == 0);
    dq_cp15_unregister();
    dq_cp15_unregister_writer();
}

TEST_CASE(test_cp15_interp_refusal_unchanged) {
    fixture();
    word(0, 0xEE110F10u); /* mrc p15,0,r0,c1,c0,0 (the reset path's stop) */
    dq_guest_cpu before = s_cpu;
    uint8_t ram_before[sizeof s_ram];
    memcpy(ram_before, s_ram, sizeof s_ram);

    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(s_interp.detail, "coprocessor");
    CHECK_EQ_INT(s_interp.fault_pc, ENTRY);
    CHECK_EQ_INT(s_interp.executed, 0);
    CHECK(memcmp(&s_cpu, &before, sizeof before) == 0);
    CHECK(memcmp(s_ram, ram_before, sizeof s_ram) == 0);

    /* CDP and a transfer to the PC stay the same named refusal. */
    word(0, 0xEE010F00u); /* cdp p15,0,c0,c1,c0,0 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(s_interp.detail, "coprocessor");
    word(0, 0xEE110FF0u); /* mrc p15,0,r15,c1,c0,0 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(s_interp.detail, "coprocessor");
    CHECK_EQ_INT(s_interp.fault_pc, ENTRY);
}

TEST_CASE(test_cp15_interp_with_resolver) {
    fixture();
    CHECK(dq_cp15_register(&g_sample));
    word(0, 0xEE110F10u); /* mrc p15,0,r0,c1,c0,0 */

    const uint32_t cpsr = s_cpu.cpsr;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], TEST_CONTROL);
    CHECK_EQ_INT(s_cpu.r[15], ENTRY + 4u);
    CHECK_EQ_INT(s_interp.executed, 1);
    CHECK_EQ_INT(s_cpu.cpsr, cpsr);
    CHECK_EQ_INT(g_calls, 1);

    /* MCR passes Rd's value to the resolver and changes no register. */
    word(4, 0xEE010F10u); /* mcr p15,0,r0,c1,c0,0 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(g_written, TEST_CONTROL);
    CHECK_EQ_INT(s_cpu.r[0], TEST_CONTROL);
    CHECK_EQ_INT(s_cpu.r[15], ENTRY + 8u);

    /* CRn 7 is the resolver's documented no-op. */
    word(8, 0xEE170F10u); /* mrc p15,0,r0,c7,c0,0 */
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_OK);
    CHECK_EQ_INT(s_cpu.r[0], 0u);
    CHECK_EQ_INT(s_interp.executed, 3);

    /* A refused CRn leaves the CPU and memory alone. */
    word(12, 0xEE150F10u); /* mrc p15,0,r0,c5,c0,0 */
    dq_guest_cpu before = s_cpu;
    CHECK_EQ_INT(dq_interp_step(&s_interp), DQ_INTERP_FAULT_UNIMPLEMENTED);
    CHECK_EQ_STR(s_interp.detail, "test-refused");
    CHECK_EQ_INT(s_interp.fault_pc, ENTRY + 12u);
    CHECK_EQ_INT(s_interp.executed, 3);
    CHECK(memcmp(&s_cpu, &before, sizeof before) == 0);
    dq_cp15_unregister();
}

TEST_CASE(test_cp15_generated_helper) {
    fixture();
    runtime_setup();

    /* No resolver: today's bytes. CRn 7 is the documented no-op, every other
     * CP15 access fails visibly. */
    runtime_coproc_write(15u, 0u, 7u, 10u, 4u, 0u);
    CHECK_EQ_INT(s_rt.fault, DQ_RUNTIME_FAULT_NONE);
    CHECK_EQ_INT(runtime_coproc_read(15u, 0u, 7u, 0u, 0u), 0u);
    CHECK_EQ_INT(s_rt.fault, DQ_RUNTIME_FAULT_NONE);
    runtime_coproc_read(15u, 0u, 1u, 0u, 0u);
    CHECK_EQ_INT(s_rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);
    /* A configuration write is the same refusal on the generated side. */
    runtime_coproc_write(15u, 0u, 6u, 0u, 0u, 0x00000001u);
    CHECK_EQ_INT(s_rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);

    /* With the resolver, the control read is its test value and no fault is
     * recorded. */
    dq_runtime_reset(&s_rt);
    runtime_setup();
    CHECK(dq_cp15_register(&g_sample));
    CHECK_EQ_INT(runtime_coproc_read(15u, 0u, 1u, 0u, 0u), TEST_CONTROL);
    CHECK_EQ_INT(s_rt.fault, DQ_RUNTIME_FAULT_NONE);
    /* The resolver answers its control write and the helper records no fault. */
    runtime_coproc_write(15u, 0u, 1u, 0u, 0u, 0x00000001u);
    CHECK_EQ_INT(g_written, 0x00000001u);
    CHECK_EQ_INT(s_rt.fault, DQ_RUNTIME_FAULT_NONE);
    /* And the reset path's DTCM write still needs a write handler: the
     * resolver refuses it, so its fault stays visible. */
    runtime_coproc_write(15u, 0u, 6u, 0u, 0u, 0x0000000Fu);
    CHECK_EQ_INT(s_rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);
    dq_runtime_reset(&s_rt);
    runtime_setup();
    /* And CRn 7 still answers the no-op through the resolver. */
    CHECK_EQ_INT(runtime_coproc_read(15u, 0u, 7u, 0u, 0u), 0u);
    CHECK_EQ_INT(s_rt.fault, DQ_RUNTIME_FAULT_NONE);

    /* An unregistered resolver restores the old failure. */
    dq_cp15_unregister();
    CHECK_EQ_INT(runtime_coproc_read(15u, 0u, 1u, 0u, 0u), 0u);
    CHECK_EQ_INT(s_rt.fault, DQ_RUNTIME_FAULT_UNIMPLEMENTED);
    dq_runtime_reset(&s_rt);
}

void test_cp15_all(void);

void test_cp15_all(void) {
    test_cp15_names();
    test_cp15_registration();
    test_cp15_default_refusal();
    test_cp15_resolver_values();
    test_cp15_write_handler_registration();
    test_cp15_write_handler();
    test_cp15_interp_write_handler();
    test_cp15_interp_refusal_unchanged();
    test_cp15_interp_with_resolver();
    test_cp15_generated_helper();
}
