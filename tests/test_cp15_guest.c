/* Guest ARM946E-S CP15 model tests (correction #2).
 *
 * Synthetic fixtures only. The one non-test constant in play is the documented
 * NDS9 identity (main ID, cache type, TCM size), cited in cp15_guest.h as a
 * model constant from GBATEK, not a reading of this repository's console.
 *
 * What these pin: the guest register file reads back exactly what the game
 * wrote; the read-only identity cannot be changed by a write; the TCM region
 * registers decode to the documented base/area encoding; refused encodings are
 * named; the model plugs into the same resolver registry both callers use; and
 * no guest CP15 access can reach the physical ARM11 interface.
 */
#include "harness.h"

#include <stdint.h>
#include <string.h>

#include "dqix3ds/cp15.h"
#include "dqix3ds/cp15_guest.h"
#include "dqix3ds/host_arm11.h"

static dq_guest_cp15 s_cp15;

static dq_cp15_access access_of(dq_cp15_kind kind, unsigned crn, unsigned crm,
                                unsigned op1, unsigned op2) {
    dq_cp15_access access;
    memset(&access, 0, sizeof access);
    access.kind = kind;
    access.cp = 15u;
    access.crn = crn;
    access.crm = crm;
    access.op1 = op1;
    access.op2 = op2;
    return access;
}

static void fixture(void) {
    dq_cp15_unregister();
    dq_guest_cp15_init(&s_cp15);
}

static uint32_t read_reg(unsigned crn, unsigned crm, unsigned op2) {
    const dq_cp15_access access = access_of(DQ_CP15_READ, crn, crm, 0u, op2);
    uint32_t value = 0xDEADBEEFu;
    const char *detail = NULL;
    CHECK_EQ_INT(dq_guest_cp15_access(&s_cp15, &access, &value, &detail),
                 DQ_CP15_OK);
    return value;
}

static void write_reg(unsigned crn, unsigned crm, unsigned op2, uint32_t value) {
    const dq_cp15_access access = access_of(DQ_CP15_WRITE, crn, crm, 0u, op2);
    uint32_t held = value;
    const char *detail = NULL;
    CHECK_EQ_INT(dq_guest_cp15_access(&s_cp15, &access, &held, &detail),
                 DQ_CP15_OK);
}

TEST_CASE(test_guest_cp15_reset_state) {
    fixture();
    CHECK_EQ_INT(s_cp15.id, DQ_GUEST_ARM9_MAIN_ID);
    CHECK_EQ_INT(s_cp15.id, 0x41059461u); /* documented NDS9 identity */
    CHECK_EQ_INT(read_reg(0u, 0u, 0u), 0x41059461u);
    CHECK_EQ_INT(read_reg(0u, 0u, 1u), DQ_GUEST_NDS9_CACHE_TYPE);
    CHECK_EQ_INT(read_reg(0u, 0u, 2u), DQ_GUEST_NDS9_TCM_SIZE);

    /* Control is clear at reset; the TCM regions carry only their size field
     * with a zero base (TRM reset behaviour). */
    CHECK_EQ_INT(read_reg(1u, 0u, 0u), 0u);
    CHECK(!dq_guest_cp15_dtcm_enabled(&s_cp15));
    CHECK(!dq_guest_cp15_itcm_enabled(&s_cp15));
    CHECK(!dq_guest_cp15_big_endian(&s_cp15));
    CHECK_EQ_INT(read_reg(9u, 1u, 0u), 5u << 1u); /* data TCM, 16 KB */
    CHECK_EQ_INT(read_reg(9u, 1u, 1u), 6u << 1u); /* instruction TCM, 32 KB */
    CHECK_EQ_INT(dq_guest_cp15_tcm_base(read_reg(9u, 1u, 0u)), 0u);
    CHECK_EQ_INT(dq_guest_cp15_tcm_bytes(read_reg(9u, 1u, 0u)), 16u * 1024u);
    CHECK_EQ_INT(dq_guest_cp15_tcm_bytes(read_reg(9u, 1u, 1u)), 32u * 1024u);
}

TEST_CASE(test_guest_cp15_control_roundtrip) {
    fixture();
    const uint32_t value = 0x00050078u; /* PU + D-cache + I-cache + TCMs + SBO */
    write_reg(1u, 0u, 0u, value);
    CHECK_EQ_INT(read_reg(1u, 0u, 0u), value);
    CHECK(dq_guest_cp15_dtcm_enabled(&s_cp15));
    CHECK(dq_guest_cp15_itcm_enabled(&s_cp15));
    CHECK(!dq_guest_cp15_big_endian(&s_cp15));

    /* Big-endian is bit 7 and reads back as written. */
    write_reg(1u, 0u, 0u, value | DQ_GUEST_CP15_C1_BIG_ENDIAN);
    CHECK(dq_guest_cp15_big_endian(&s_cp15));
    CHECK_EQ_INT(read_reg(1u, 0u, 0u), value | DQ_GUEST_CP15_C1_BIG_ENDIAN);
}

TEST_CASE(test_guest_cp15_identity_is_read_only) {
    fixture();
    const dq_cp15_access write = access_of(DQ_CP15_WRITE, 0u, 0u, 0u, 0u);
    uint32_t value = 0u;
    const char *detail = NULL;

    /* TRM: writes to c0 are Unpredictable. The model accepts the transfer (real
     * hardware does) and keeps the documented identity. */
    CHECK_EQ_INT(dq_guest_cp15_access(&s_cp15, &write, &value, &detail),
                 DQ_CP15_OK);
    CHECK_EQ_INT(s_cp15.ignored_writes, 1u);
    CHECK_EQ_INT(read_reg(0u, 0u, 0u), DQ_GUEST_ARM9_MAIN_ID);
    CHECK_EQ_INT(read_reg(0u, 0u, 1u), DQ_GUEST_NDS9_CACHE_TYPE);
    CHECK_EQ_INT(read_reg(0u, 0u, 2u), DQ_GUEST_NDS9_TCM_SIZE);

    /* An unknown c0 selector is named, not answered. */
    const dq_cp15_access odd = access_of(DQ_CP15_READ, 0u, 0u, 0u, 3u);
    value = 0x12345678u;
    CHECK_EQ_INT(dq_guest_cp15_access(&s_cp15, &odd, &value, &detail),
                 DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "c0-op2");
    CHECK_EQ_INT(value, 0x12345678u);
}

TEST_CASE(test_guest_cp15_tcm_regions) {
    fixture();
    /* A test-configured data TCM: base 0x027E0000, area field 5 (16 KB). */
    const uint32_t data = 0x027E0000u | (5u << 1u);
    write_reg(9u, 1u, 0u, data);
    CHECK_EQ_INT(read_reg(9u, 1u, 0u), data);
    CHECK_EQ_INT(dq_guest_cp15_tcm_base(data), 0x027E0000u);
    CHECK_EQ_INT(dq_guest_cp15_tcm_area(data), 5u);
    CHECK_EQ_INT(dq_guest_cp15_tcm_bytes(data), 16u * 1024u);

    /* Instruction TCM: base 0x01FF8000, area field 6 (32 KB). */
    const uint32_t insn = 0x01FF8000u | (6u << 1u);
    write_reg(9u, 1u, 1u, insn);
    CHECK_EQ_INT(dq_guest_cp15_tcm_base(insn), 0x01FF8000u);
    CHECK_EQ_INT(dq_guest_cp15_tcm_bytes(insn), 32u * 1024u);

    /* Areas below the documented minimum decode to zero bytes, not a guessed
     * size. */
    CHECK_EQ_INT(dq_guest_cp15_tcm_bytes(0u), 0u);
    CHECK_EQ_INT(dq_guest_cp15_tcm_bytes(2u << 1u), 0u);
    CHECK_EQ_INT(dq_guest_cp15_tcm_bytes(3u << 1u), 4096u);

    /* The protection region (c6) is a different register from the TCM: writing
     * c6 must not move the DTCM. */
    const uint32_t tcm_before = read_reg(9u, 1u, 0u);
    write_reg(6u, 0u, 0u, 0x00000031u);
    CHECK_EQ_INT(read_reg(6u, 0u, 0u), 0x00000031u);
    CHECK_EQ_INT(read_reg(9u, 1u, 0u), tcm_before);
}

TEST_CASE(test_guest_cp15_map_roundtrip) {
    fixture();
    write_reg(2u, 0u, 0u, 0x00000001u); /* data cache config */
    write_reg(2u, 0u, 1u, 0x00000002u); /* instruction cache config */
    CHECK_EQ_INT(read_reg(2u, 0u, 0u), 0x00000001u);
    CHECK_EQ_INT(read_reg(2u, 0u, 1u), 0x00000002u);

    write_reg(3u, 0u, 0u, 0x00000003u);
    CHECK_EQ_INT(read_reg(3u, 0u, 0u), 0x00000003u);

    /* c5 selects the permission set by CRm (0 = data, 1 = instruction,
     * 2 = extended data, 3 = extended instruction), not by op2. */
    write_reg(5u, 0u, 0u, 0x00000021u);
    write_reg(5u, 3u, 0u, 0x00000022u);
    CHECK_EQ_INT(read_reg(5u, 0u, 0u), 0x00000021u);
    CHECK_EQ_INT(read_reg(5u, 3u, 0u), 0x00000022u);

    write_reg(6u, 3u, 1u, 0x0000800Bu);
    CHECK_EQ_INT(read_reg(6u, 3u, 1u), 0x0000800Bu);
    write_reg(9u, 0u, 0u, 0x00000004u); /* cache lockdown */
    CHECK_EQ_INT(read_reg(9u, 0u, 0u), 0x00000004u);
    write_reg(13u, 0u, 0u, 0x00000005u);
    CHECK_EQ_INT(read_reg(13u, 0u, 0u), 0x00000005u);
    write_reg(15u, 0u, 1u, 0x00000006u);
    CHECK_EQ_INT(read_reg(15u, 0u, 1u), 0x00000006u);

    /* c7 is maintenance: writes count, reads are the documented 0. */
    const uint32_t ops = s_cp15.cache_ops;
    write_reg(7u, 5u, 0u, 0u);
    CHECK_EQ_INT(s_cp15.cache_ops, ops + 1u);
    CHECK_EQ_INT(read_reg(7u, 0u, 0u), 0u);
}

TEST_CASE(test_guest_cp15_refusals_are_named) {
    fixture();
    const char *detail = NULL;
    uint32_t value = 0xDEADBEEFu;

    /* TRM Table 2-1: c4/c8/c10/c11/c12/c14 are Unpredictable. */
    const dq_cp15_access undefined =
        access_of(DQ_CP15_READ, 4u, 0u, 0u, 0u);
    CHECK_EQ_INT(dq_guest_cp15_access(&s_cp15, &undefined, &value, &detail),
                 DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "cp15-register");
    CHECK_EQ_INT(value, 0xDEADBEEFu);

    /* Every ARM946E-S register in this map uses op1 = 0. */
    const dq_cp15_access op1 = access_of(DQ_CP15_READ, 1u, 0u, 1u, 0u);
    CHECK_EQ_INT(dq_guest_cp15_access(&s_cp15, &op1, &value, &detail),
                 DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "cp15-op1");

    /* A wrong selector on a known register is named too. */
    const dq_cp15_access c1_bad = access_of(DQ_CP15_READ, 1u, 1u, 0u, 0u);
    CHECK_EQ_INT(dq_guest_cp15_access(&s_cp15, &c1_bad, &value, &detail),
                 DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "c1-encoding");

    /* Another coprocessor never reaches the model's register map. */
    dq_cp15_access cp14 = access_of(DQ_CP15_READ, 1u, 0u, 0u, 0u);
    cp14.cp = 14u;
    CHECK_EQ_INT(dq_guest_cp15_access(&s_cp15, &cp14, &value, &detail),
                 DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "coprocessor");

    /* A missing context or access is named, never guessed. */
    CHECK_EQ_INT(dq_guest_cp15_access(NULL, &undefined, &value, &detail),
                 DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "argument");
    CHECK_EQ_INT(dq_guest_cp15_access(&s_cp15, NULL, &value, &detail),
                 DQ_CP15_REFUSED);
}

TEST_CASE(test_guest_cp15_registry) {
    fixture();
    CHECK(dq_guest_cp15_install(&s_cp15));
    const dq_cp15_resolver *installed = dq_cp15_resolver_get();
    CHECK(installed != NULL);
    CHECK_EQ_STR(installed->name, "arm946e-s-guest");

    /* The registry path both callers use now answers from the model. */
    const dq_cp15_access control = access_of(DQ_CP15_READ, 1u, 0u, 0u, 0u);
    uint32_t value = 0u;
    const char *detail = NULL;
    CHECK_EQ_INT(dq_cp15_read(&control, &value, &detail), DQ_CP15_OK);
    CHECK_EQ_INT(value, 0u);

    /* The documented identity comes through the same path. */
    const dq_cp15_access id = access_of(DQ_CP15_READ, 0u, 0u, 0u, 0u);
    CHECK_EQ_INT(dq_cp15_read(&id, &value, &detail), DQ_CP15_OK);
    CHECK_EQ_INT(value, DQ_GUEST_ARM9_MAIN_ID);

    /* One resolver at a time: a second install keeps the first. */
    dq_guest_cp15 second;
    dq_guest_cp15_init(&second);
    CHECK(!dq_guest_cp15_install(&second));

    /* Uninstalling restores the old, named refusal. */
    dq_guest_cp15_uninstall();
    CHECK(dq_cp15_resolver_get() == NULL);
    value = 0xDEADBEEFu;
    CHECK_EQ_INT(dq_cp15_read(&control, &value, &detail), DQ_CP15_REFUSED);
    CHECK_EQ_STR(detail, "coprocessor");
    CHECK_EQ_INT(value, 0xDEADBEEFu);
}

static unsigned s_host_applies;
static dq_host_arm11_config s_host_seen;

static bool host_apply(void *context, const dq_host_arm11_config *config) {
    (void)context;
    s_host_applies++;
    s_host_seen = *config;
    return true;
}

static const dq_host_arm11_ops g_host = {"test-host", host_apply};

TEST_CASE(test_guest_cp15_never_reaches_host_arm11) {
    fixture();
    dq_host_arm11_uninstall();
    dq_host_arm11_reset_count();
    s_host_applies = 0u;

    CHECK(dq_guest_cp15_install(&s_cp15));

    /* Hammer the guest map, including every write path. */
    write_reg(1u, 0u, 0u, 0x00050078u);
    write_reg(9u, 1u, 0u, 0x027E0000u | (5u << 1u));
    write_reg(9u, 1u, 1u, 0x01FF8000u | (6u << 1u));
    write_reg(7u, 5u, 0u, 0u);
    (void)read_reg(0u, 0u, 0u);
    (void)read_reg(13u, 0u, 0u);

    /* No guest access reached the physical interface, and none installed one. */
    CHECK_EQ_INT(s_host_applies, 0u);
    CHECK_EQ_INT(dq_host_arm11_apply_count(), 0u);
    CHECK(dq_host_arm11_ops_get() == NULL);

    /* An incomplete platform record is refused. */
    dq_host_arm11_ops broken = {"test-broken", NULL};
    CHECK(!dq_host_arm11_install(&broken, NULL));
    CHECK(!dq_host_arm11_install(NULL, NULL));

    /* It only runs when the platform layer installs and calls it explicitly. */
    CHECK(dq_host_arm11_install(&g_host, NULL));
    CHECK(!dq_host_arm11_install(&g_host, NULL)); /* one at a time */
    CHECK_EQ_INT(s_host_applies, 0u); /* installing is not applying */

    dq_host_arm11_config config;
    config.clock_mhz = 804u;
    config.caches_enabled = true;
    CHECK(dq_host_arm11_apply(&config));
    CHECK_EQ_INT(s_host_applies, 1u);
    CHECK_EQ_INT(s_host_seen.clock_mhz, 804u);
    CHECK(s_host_seen.caches_enabled);
    CHECK_EQ_INT(dq_host_arm11_apply_count(), 1u);

    dq_guest_cp15_uninstall();
    dq_host_arm11_uninstall();
    dq_host_arm11_reset_count();
}

void test_cp15_guest_all(void);

void test_cp15_guest_all(void) {
    test_guest_cp15_reset_state();
    test_guest_cp15_control_roundtrip();
    test_guest_cp15_identity_is_read_only();
    test_guest_cp15_tcm_regions();
    test_guest_cp15_map_roundtrip();
    test_guest_cp15_refusals_are_named();
    test_guest_cp15_registry();
    test_guest_cp15_never_reaches_host_arm11();
}
