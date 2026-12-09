#include "dqix3ds/report.h"
#include "dqix3ds/report_digest.h"
#include "harness.h"

#include <stdio.h>
#include <string.h>

/* Known-answer fixtures: digests computed once with an independent SHA-256
 * (Python hashlib) over the documented byte streams. They pin the field order,
 * the little-endian encoding and the sampling, not any device behaviour. */
static const char CPU_FIXTURE_HEX[] =
    "053da3172b603071a88436f8c4caf0d1d65ee8479f071216d21516e1babffde0";
static const char MEMORY_FIXTURE_HEX[] =
    "957ab7fce81b1d27dd8a4af6ec0da455be4134b755bf9bff84b06abe61c51c59";
static const char RENDER_FIXTURE_HEX[] =
    "15d2358696539d2caa295c932c7361a2abd8a1c71b4716df95ffdd93920063c0";

/* r[i] = i, cpsr = 0x13 (Supervisor/ARM), banked_sp[i] = 0x200 + i,
 * banked_lr[i] = 0x300 + i, banked_spsr[i] = 0x400 + i,
 * r8_12_user[i] = 0x500 + i, r8_12_fiq[i] = 0x600 + i. */
static void fill_cpu(dq_guest_cpu *cpu) {
    memset(cpu, 0, sizeof *cpu);
    for (unsigned i = 0; i < DQ_CPU_REGISTER_COUNT; i++) {
        cpu->r[i] = i;
    }
    cpu->cpsr = 0x00000013u;
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++) {
        cpu->banked_sp[i] = 0x200u + i;
        cpu->banked_lr[i] = 0x300u + i;
        cpu->banked_spsr[i] = 0x400u + i;
    }
    for (unsigned i = 0; i < 5u; i++) {
        cpu->r8_12_user[i] = 0x500u + i;
        cpu->r8_12_fiq[i] = 0x600u + i;
    }
}

TEST_CASE(test_cpu_digest_fixture) {
    dq_guest_cpu cpu;
    fill_cpu(&cpu);
    char hex[DQ_SHA256_HEX + 1];
    CHECK_EQ_INT(dq_report_digest_cpu(&cpu, hex), DQ_DIGEST_OK);
    CHECK(strcmp(hex, CPU_FIXTURE_HEX) == 0);
    CHECK(dq_report_digest_hex_ok(hex));
    CHECK_EQ_INT(strlen(hex), DQ_SHA256_HEX);

    /* Deterministic: the same state twice is the same hex. */
    char again[DQ_SHA256_HEX + 1];
    CHECK_EQ_INT(dq_report_digest_cpu(&cpu, again), DQ_DIGEST_OK);
    CHECK(strcmp(hex, again) == 0);

    /* Sensitive to the last field in the documented order. */
    cpu.r8_12_fiq[4] ^= 0x1u;
    char changed[DQ_SHA256_HEX + 1];
    CHECK_EQ_INT(dq_report_digest_cpu(&cpu, changed), DQ_DIGEST_OK);
    CHECK(strcmp(hex, changed) != 0);
}

TEST_CASE(test_cpu_digest_refusals) {
    char hex[DQ_SHA256_HEX + 1];
    const dq_guest_cpu *null_cpu = NULL;
    CHECK_EQ_INT(dq_report_digest_cpu(null_cpu, hex), DQ_DIGEST_NO_CPU);
    CHECK(hex[0] == '\0');

    /* A zeroed state has CPSR mode 0, which is not an ARM mode. */
    dq_guest_cpu zeroed;
    memset(&zeroed, 0, sizeof zeroed);
    CHECK_EQ_INT(dq_report_digest_cpu(&zeroed, hex), DQ_DIGEST_NO_CPU);
    CHECK(hex[0] == '\0');

    /* An unallocated mode encoding is refused as well. */
    fill_cpu(&zeroed);
    zeroed.cpsr = (zeroed.cpsr & ~DQ_CPSR_MODE_MASK) | 0x14u;
    CHECK_EQ_INT(dq_report_digest_cpu(&zeroed, hex), DQ_DIGEST_NO_CPU);

    /* A NULL destination hashes and writes nothing. */
    dq_guest_cpu cpu;
    fill_cpu(&cpu);
    CHECK_EQ_INT(dq_report_digest_cpu(&cpu, NULL), DQ_DIGEST_NULL_OUTPUT);
}

TEST_CASE(test_memory_digest_fixture) {
    uint32_t words[64];
    for (unsigned i = 0; i < 64u; i++) {
        words[i] = i;
    }
    char hex[DQ_SHA256_HEX + 1];
    CHECK_EQ_INT(dq_report_digest_memory(words, sizeof words, hex),
                 DQ_DIGEST_OK);
    CHECK(strcmp(hex, MEMORY_FIXTURE_HEX) == 0);
    CHECK(dq_report_digest_hex_ok(hex));

    /* Only words 0, 16, 32 and 48 are sampled: a change between samples
     * cannot change the digest. */
    words[1] = 0xFFFFu;
    char same[DQ_SHA256_HEX + 1];
    CHECK_EQ_INT(dq_report_digest_memory(words, sizeof words, same),
                 DQ_DIGEST_OK);
    CHECK(strcmp(hex, same) == 0);

    words[16] = 0xFFFFu;
    char changed[DQ_SHA256_HEX + 1];
    CHECK_EQ_INT(dq_report_digest_memory(words, sizeof words, changed),
                 DQ_DIGEST_OK);
    CHECK(strcmp(hex, changed) != 0);

    /* A trailing partial word is ignored, not padded or invented. */
    char trailing[DQ_SHA256_HEX + 1];
    for (unsigned i = 0; i < 64u; i++) {
        words[i] = i;
    }
    CHECK_EQ_INT(dq_report_digest_memory(words, sizeof words - 2u, trailing),
                 DQ_DIGEST_OK);
    CHECK(strcmp(hex, trailing) == 0);
}

TEST_CASE(test_memory_digest_refusals) {
    char hex[DQ_SHA256_HEX + 1];
    CHECK_EQ_INT(dq_report_digest_memory(NULL, 256u, hex), DQ_DIGEST_NO_MEMORY);
    CHECK(hex[0] == '\0');

    uint32_t word = 1;
    CHECK_EQ_INT(dq_report_digest_memory(&word, sizeof word - 1u, hex),
                 DQ_DIGEST_NO_MEMORY);
    CHECK_EQ_INT(dq_report_digest_memory(&word, 0u, hex), DQ_DIGEST_NO_MEMORY);

    CHECK_EQ_INT(dq_report_digest_memory(&word, sizeof word, NULL),
                 DQ_DIGEST_NULL_OUTPUT);
}

TEST_CASE(test_render_digest_fixture) {
    uint16_t pixels[16];
    for (unsigned i = 0; i < 16u; i++) {
        pixels[i] = (uint16_t)(0x8000u + i);
    }
    char hex[DQ_SHA256_HEX + 1];
    CHECK_EQ_INT(dq_report_digest_rgb565(pixels, 16u, hex), DQ_DIGEST_OK);
    CHECK(strcmp(hex, RENDER_FIXTURE_HEX) == 0);
    CHECK(dq_report_digest_hex_ok(hex));

    pixels[15] ^= 0x1u;
    char changed[DQ_SHA256_HEX + 1];
    CHECK_EQ_INT(dq_report_digest_rgb565(pixels, 16u, changed), DQ_DIGEST_OK);
    CHECK(strcmp(hex, changed) != 0);
}

TEST_CASE(test_render_digest_refusals) {
    char hex[DQ_SHA256_HEX + 1];
    uint16_t pixel = 0x8000u;
    CHECK_EQ_INT(dq_report_digest_rgb565(NULL, 1u, hex), DQ_DIGEST_NO_PIXELS);
    CHECK(hex[0] == '\0');
    CHECK_EQ_INT(dq_report_digest_rgb565(&pixel, 0u, hex), DQ_DIGEST_NO_PIXELS);
    CHECK_EQ_INT(dq_report_digest_rgb565(&pixel, 1u, NULL),
                 DQ_DIGEST_NULL_OUTPUT);
}

TEST_CASE(test_digest_hex_format) {
    CHECK(dq_report_digest_hex_ok(CPU_FIXTURE_HEX));
    CHECK(!dq_report_digest_hex_ok(NULL));
    CHECK(!dq_report_digest_hex_ok(""));

    char upper[DQ_SHA256_HEX + 1];
    for (unsigned i = 0; i < DQ_SHA256_HEX; i++) {
        upper[i] = 'A';
    }
    upper[DQ_SHA256_HEX] = '\0';
    CHECK(!dq_report_digest_hex_ok(upper));

    char short_hex[DQ_SHA256_HEX + 1];
    memcpy(short_hex, CPU_FIXTURE_HEX, DQ_SHA256_HEX - 1u);
    short_hex[DQ_SHA256_HEX - 1u] = '\0';
    CHECK(!dq_report_digest_hex_ok(short_hex));

    CHECK(!dq_report_digest_hex_ok("g53da3172b603071a88436f8c4caf0d1d65ee"
                                  "8479f071216d21516e1babffde0"));

    CHECK(strcmp(dq_digest_result_str(DQ_DIGEST_OK), "ok") == 0);
    CHECK(strcmp(dq_digest_result_str(DQ_DIGEST_NO_CPU), "no-cpu") == 0);
    CHECK(strcmp(dq_digest_result_str(DQ_DIGEST_NO_MEMORY), "no-memory") == 0);
    CHECK(strcmp(dq_digest_result_str(DQ_DIGEST_NO_PIXELS), "no-pixels") == 0);
    CHECK(strcmp(dq_digest_result_str(DQ_DIGEST_NULL_OUTPUT),
                 "null-output") == 0);
}

static void base_report(dq_report *report) {
    memset(report, 0, sizeof *report);
    report->test_id = "m2-digest-test";
    report->workload = "synthetic";
    report->result = "pass";
    report->frames = 600u;
    dq_timing_init(&report->timing, 16667u);
    report->device.model = "new3ds";
    report->device.launch = "cia";
    report->device.display_mode = "dual-native";
    report->device.app_mem_kb = 126976u;
}

TEST_CASE(test_report_digests_object) {
    char without[4096];
    char empty[4096];
    dq_report report;
    base_report(&report);

    /* No pointer and a pointer with every member NULL are the same document. */
    CHECK(dq_report_write(without, sizeof without, &report));
    dq_report_digests none = {NULL, NULL, NULL};
    report.digests = &none;
    CHECK(dq_report_write(empty, sizeof empty, &report));
    CHECK(strcmp(without, empty) == 0);
    CHECK(strstr(without, "\"digests\"") == NULL);

    /* Only the digest that was computed appears. */
    dq_report_digests some = {CPU_FIXTURE_HEX, NULL, RENDER_FIXTURE_HEX};
    report.digests = &some;
    char buffer[4096];
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    /* Exactly the two computed digests, in cpu-then-render order: the
     * report's own "memory" object is not a digest, so the digests object
     * must not gain a memory key. */
    char exact[512];
    (void)snprintf(exact, sizeof exact,
                   "\"digests\":{\"cpu\":\"%s\",\"render\":\"%s\"}",
                   CPU_FIXTURE_HEX, RENDER_FIXTURE_HEX);
    CHECK(strstr(buffer, exact) != NULL);

    /* The report still parses as the gate expects: closed object, no trailing
     * separators around the digests member. */
    CHECK(strchr(buffer, '{') == buffer);
    CHECK(buffer[strlen(buffer) - 1u] == '}');
    CHECK(strstr(buffer, "\"digests\":{") != NULL);
    CHECK(strstr(buffer, "},\"digests\"") != NULL);

    /* A too-small buffer still fails cleanly with digests present. */
    char small[32];
    CHECK(!dq_report_write(small, sizeof small, &report));
}

static void test_report_entry_object(void);
static void test_report_guest_object(void);
static void test_report_skipped_reason(void);

void test_report_digest_all(void) {
    test_cpu_digest_fixture();
    test_cpu_digest_refusals();
    test_memory_digest_fixture();
    test_memory_digest_refusals();
    test_render_digest_fixture();
    test_render_digest_refusals();
    test_digest_hex_format();
    test_report_digests_object();
    test_report_entry_object();
    test_report_guest_object();
    test_report_skipped_reason();
}

/* CTR-279: a run that could not apply a check says which one and why, and a
 * run that applied every check keeps the previous document's exact bytes. */
TEST_CASE(test_report_skipped_reason) {
    char without[4096];
    char skipped[4096];
    dq_report report;
    base_report(&report);
    report.result = "measurement";

    CHECK(dq_report_write(without, sizeof without, &report));
    CHECK(strstr(without, "\"skipped\"") == NULL);

    report.skipped = "frame-timing: present=0, no frame was drawn";
    CHECK(dq_report_write(skipped, sizeof skipped, &report));
    CHECK(strstr(skipped,
                 "\"skipped\":\"frame-timing: present=0, no frame was drawn\"")
          != NULL);
    CHECK(strstr(skipped, "\"result\":\"measurement\"" ) != NULL);
    CHECK(skipped[strlen(skipped) - 1u] == '}');
}

/* M2-128: the interpreted reset entry's stop reaches the report, and a run
 * that did not attempt the entry keeps the previous document's exact bytes. */
TEST_CASE(test_report_entry_object) {
    char without[4096];
    char empty[4096];
    dq_report report;
    base_report(&report);

    /* No pointer and a pointer with a zeroed stop are not the same document:
     * a pointer means the entry ran, so the object is written. The M1-shaped
     * document has no entry key at all. */
    CHECK(dq_report_write(without, sizeof without, &report));
    CHECK(strstr(without, "\"entry\"") == NULL);
    dq_report_entry zeroed;
    memset(&zeroed, 0, sizeof zeroed);
    report.entry = &zeroed;
    CHECK(dq_report_write(empty, sizeof empty, &report));
    CHECK(strstr(empty, "\"entry\"") != NULL);

    /* A stop as a fixture, decimal fields in written order: entry 0x02000800
     * (33556480), six executed instructions, the named refusal and its class,
     * the stop PC 0x02000AB0 (33557168) and IME still masked. The values are
     * CTR-101's; the real image's current stop is asserted in
     * tests/test_game_runtime.c. */
    dq_report_entry entry;
    memset(&entry, 0, sizeof entry);
    entry.pc = 0x02000800u;
    entry.executed = 6u;
    entry.fault = "unimplemented";
    entry.detail = "coprocessor";
    entry.fault_pc = 0x02000AB0u;
    entry.ime = 0u;
    report.entry = &entry;
    char buffer[4096];
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"entry\":{\"pc\":33556480,\"executed\":6,"
                         "\"fault\":\"unimplemented\","
                         "\"detail\":\"coprocessor\","
                         "\"fault_pc\":33557168,\"ime\":0}") != NULL);

    /* A stop with no refusal class still writes `detail`, as "none": the
     * gate requires the key to be a string, and an absent key would be
     * refused as `report-entry`. */
    dq_report_entry clean;
    memset(&clean, 0, sizeof clean);
    clean.pc = 0x02000800u;
    clean.fault = "none";
    report.entry = &clean;
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"detail\":\"none\"") != NULL);
    CHECK(strchr(buffer, '{') == buffer);
    CHECK(buffer[strlen(buffer) - 1u] == '}');
    CHECK(strstr(buffer, "\"fault\":\"none\"") != NULL);
    CHECK(strcmp(buffer, without) != 0);

    /* A too-small buffer still fails cleanly with the object present. */
    report.entry = &entry;
    char small[32];
    CHECK(!dq_report_write(small, sizeof small, &report));
}

/* CTR-199: the frame loop's accounting reaches the report only when a bank was
 * registered, and a run that retired nothing is written honestly as zero. */
TEST_CASE(test_report_guest_object) {
    char without[4096];
    dq_report report;
    base_report(&report);

    CHECK(dq_report_write(without, sizeof without, &report));
    CHECK(strstr(without, "\"guest\"") == NULL);

    /* A pointer with no bank id is the same document: nothing was registered. */
    dq_report_guest empty;
    memset(&empty, 0, sizeof empty);
    report.guest = &empty;
    char same[4096];
    CHECK(dq_report_write(same, sizeof same, &report));
    CHECK(strcmp(without, same) == 0);

    /* The bank build's shape, decimal fields in written order. */
    dq_report_guest guest;
    memset(&guest, 0, sizeof guest);
    guest.bank = "ctr016-wide";
    guest.pc = 33556480u; /* 0x02000800 */
    guest.mode = "arm";
    guest.fault = "none";
    guest.fault_pc = 0u;
    guest.steps = 600u;
    guest.executed = 0u;
    guest.insns = 0u;
    guest.dispatches = 0u;
    guest.irq_entries = 0u;
    guest.slice_us = 0u;
    guest.uncovered = 0u;
    report.guest = &guest;
    char buffer[4096];
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"guest\":{\"bank\":\"ctr016-wide\",\"pc\":33556480,"
                         "\"mode\":\"arm\",\"fault\":\"none\",\"fault_pc\":0,"
                         "\"steps\":600,\"executed\":0,\"insns\":0,"
                         "\"dispatches\":0,\"irq\":0,\"slice_us\":0,"
                         "\"uncovered\":0,\"parked_steps\":0,\"wait_steps\":0," "\"mem_reads\":0,\"mem_writes\":0," "\"ns_per_dispatch\":0,\"mips_x1000\":0,\"ns_per_mem_op\":0," "\"last_pc\":0,\"ime\":0,\"ie\":0," "\"if\":0,\"irq_handler\":0,\"i_masked\":0}") != NULL);
    CHECK(strchr(buffer, '{') == buffer);
    CHECK(buffer[strlen(buffer) - 1u] == '}');

    /* A stall names its PC, mode and fault in the document itself. */
    guest.pc = 33527508u; /* 0x01FF96D4 */
    guest.fault = "dispatch";
    guest.fault_pc = 33527508u;
    guest.steps = 603u;
    guest.executed = 1u;
    guest.insns = 385648u;
    guest.dispatches = 2411u;
    guest.slice_us = 200497u;
    guest.uncovered = 3u;
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"pc\":33527508,\"mode\":\"arm\","
                         "\"fault\":\"dispatch\",\"fault_pc\":33527508,") != NULL);
    CHECK(strstr(buffer, "\"insns\":385648,\"dispatches\":2411,\"irq\":0,"
                                      "\"slice_us\":200497,\"uncovered\":3," "\"parked_steps\":0,\"wait_steps\":0," "\"mem_reads\":0,\"mem_writes\":0,"
                         "\"ns_per_dispatch\":83159,\"mips_x1000\":1923,\"ns_per_mem_op\":0,"
                         "\"last_pc\":0,\"ime\":0,\"ie\":0,\"if\":0,"
                         "\"irq_handler\":0,\"i_masked\":0}") != NULL);

    /* Per-bank hit counts: a linked table with 0 hits did not execute, so
     * the document names which banks actually answered (CTR-203). */
    dq_report_bank banks[2] = {{"arm9-reset", 612u}, {"itcm-reset", 1488u}};
    guest.banks = banks;
    guest.bank_count = 2u;
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"banks\":{\"arm9-reset\":612,\"itcm-reset\":1488}") !=
          NULL);
    guest.banks = NULL;
    guest.bank_count = 0u;
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"banks\"") == NULL);

    /* A run that did retire instructions carries the count, not a zero. */
    guest.executed = 600u;
    guest.insns = 1234u;
    guest.dispatches = 77u;
    guest.irq_entries = 2u;
    CHECK(dq_report_write(buffer, sizeof buffer, &report));
    CHECK(strstr(buffer, "\"executed\":600,\"insns\":1234,\"dispatches\":77,"
                         "\"irq\":2") != NULL);

    char small[32];
    CHECK(!dq_report_write(small, sizeof small, &report));
}
