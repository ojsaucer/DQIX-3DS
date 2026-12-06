/* Host tests for the log and report vocabulary the research loop reads.
 *
 * Every on-device line the owner pastes back must be machine-parsable: the
 * diagnostic names, the runtime fault names, the report's keys and the update
 * status names are all a contract, so a rename that would silently break a
 * grep fails here first. These are format tests, not hardware evidence.
 */
#include "dqix3ds/diag.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/report.h"
#include "dqix3ds/timing.h"
#include "dqix3ds/smoke.h"
#include "dqix3ds/update.h"
#include "dqix3ds/version.h"

#include <stdio.h>
#include <string.h>

#include "harness.h"

static int is_clean_token(const char *s) {
    if (s == NULL || s[0] == '\0') {
        return 0;
    }
    for (const char *p = s; *p; p++) {
        const char c = *p;
        const int ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                       c == '_' || c == '-';
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

TEST_CASE(test_live_diag_vocabulary) {
    static const char *const expected[DQ_DIAG_CODE_MAX] = {
        "boot", "env_probed", "display_ready", "audio_ready",
        "audio_unavailable", "asset_pack_open", "asset_pack_rejected",
        "frame_stall", "apt_pause", "apt_resume", "shutdown",
    };
    CHECK_EQ_INT(DQ_DIAG_CODE_MAX, 11);
    for (unsigned i = 0; i < DQ_DIAG_CODE_MAX; i++) {
        const char *name = dq_diag_code_str((dq_diag_code)i);
        CHECK_EQ_STR(name, expected[i]);
        CHECK(is_clean_token(name));
        for (unsigned j = 0; j < i; j++) {
            CHECK(strcmp(name, expected[j]) != 0);
        }
    }
    CHECK_EQ_STR(dq_diag_code_str(DQ_DIAG_CODE_MAX), "unknown");
    CHECK_EQ_STR(dq_diag_code_str((dq_diag_code)999), "unknown");
}

TEST_CASE(test_live_fault_vocabulary) {
    static const struct {
        dq_runtime_fault fault;
        const char *name;
    } faults[] = {
        {DQ_RUNTIME_FAULT_NONE, "none"},
        {DQ_RUNTIME_FAULT_BUS, "bus"},
        {DQ_RUNTIME_FAULT_DISPATCH, "dispatch"},
        {DQ_RUNTIME_FAULT_UNIMPLEMENTED, "unimplemented"},
        {DQ_RUNTIME_FAULT_RETURN_STACK, "return-stack"},
        {DQ_RUNTIME_FAULT_STOP, "stop"},
    };
    const unsigned count = (unsigned)(sizeof faults / sizeof faults[0]);
    CHECK_EQ_INT(count, 6);
    for (unsigned i = 0; i < count; i++) {
        const char *name = dq_runtime_fault_str(faults[i].fault);
        CHECK_EQ_STR(name, faults[i].name);
        CHECK(is_clean_token(name));
        for (unsigned j = 0; j < i; j++) {
            CHECK(strcmp(name, faults[j].name) != 0);
        }
    }
    CHECK_EQ_STR(dq_runtime_fault_str((dq_runtime_fault)999), "unknown");
}

TEST_CASE(test_live_report_keys) {
    dq_timing timing;
    dq_timing_init(&timing, 16667);
    dq_timing_add(&timing, 16000);
    dq_timing_add(&timing, 16000);

    dq_diag diag;
    dq_diag_init(&diag);
    dq_diag_event(&diag, DQ_DIAG_BOOT, 0, 10);
    dq_diag_event(&diag, DQ_DIAG_BOOT, 0, 20);
    dq_diag_event(&diag, DQ_DIAG_SHUTDOWN, 0, 30);

    dq_report report;
    memset(&report, 0, sizeof report);
    report.test_id = "m1-presentation";
    report.workload = "synthetic-4:3-pattern-600f";
    report.result = "pass";
    report.frames = 2;
    report.timing = timing;
    report.diag = &diag;

    char buf[8192];
    CHECK(dq_report_write(buf, sizeof buf, &report));

    /* Required top-level keys, in their emitted order. */
    const char *keys[] = {
        "\"schema\"", "\"tool\"", "\"version\"", "\"build_id\"",
        "\"test_id\"", "\"workload\"", "\"result\"", "\"frame\"",
        "\"device\"", "\"audio\"", "\"memory\"", "\"events\"",
    };
    const char *previous = buf;
    for (unsigned i = 0; i < (unsigned)(sizeof keys / sizeof keys[0]); i++) {
        const char *at = strstr(buf, keys[i]);
        CHECK(at != NULL);
        if (at != NULL) {
            CHECK(at > previous);
            previous = at;
        }
    }
    /* The document is compact, so a captured report greps without spaces. */
    CHECK(strstr(buf, "\"tool\":\"dqix3ds\"") != NULL);
    CHECK(strstr(buf, DQIX3DS_BUILD_ID) != NULL);
    CHECK(strstr(buf, "\"boot\":2") != NULL);
    CHECK(strstr(buf, "\"shutdown\":1") != NULL);
    CHECK(strstr(buf, "\"asset_pack\"") == NULL);
    /* No smoke object in a normal build, so the M1 document keeps its bytes. */
    CHECK(strstr(buf, "\"smoke\"") == NULL);

    /* The summary line must parse back into the same numbers. */
    char summary[160];
    dq_report_summary(summary, sizeof summary, &report);
    char result[16];
    unsigned frames = 0;
    unsigned p50 = 0;
    unsigned p50_dec = 0;
    unsigned p99 = 0;
    unsigned p99_dec = 0;
    unsigned misses = 0;
    const int fields = sscanf(summary, "%15s frames=%u p50=%u.%ums p99=%u.%ums "
                                       "misses=%u",
                              result, &frames, &p50, &p50_dec, &p99, &p99_dec,
                              &misses);
    CHECK_EQ_INT(fields, 7);
    CHECK_EQ_STR(result, "pass");
    /* A percentile is a bucket's upper edge, so compare with the timing
     * bucket rather than hard-coding a microsecond value here. */
    const uint32_t p50_us = dq_timing_percentile_us(&timing, 50);
    const uint32_t p99_us = dq_timing_percentile_us(&timing, 99);
    CHECK_EQ_INT(frames, 2);
    CHECK_EQ_INT(p50, p50_us / 1000u);
    CHECK_EQ_INT(p50_dec, (p50_us % 1000u) / 10u);
    CHECK_EQ_INT(p99, p99_us / 1000u);
    CHECK_EQ_INT(p99_dec, (p99_us % 1000u) / 10u);
    CHECK_EQ_INT(misses, 0);
}

TEST_CASE(test_live_smoke_fault_names) {
    /* A pasted smoke report must name the fault, so every enum value is
     * round-tripped through the document, not just the six names directly. */
    dq_smoke_result smoke;
    memset(&smoke, 0, sizeof smoke);
    smoke.state = "returned";
    for (unsigned fault = 0; fault <= (unsigned)DQ_RUNTIME_FAULT_STOP; fault++) {
        smoke.fault = fault;
        dq_report report;
        memset(&report, 0, sizeof report);
        report.result = "pass";
        report.smoke = &smoke;
        char buf[4096];
        CHECK(dq_report_write(buf, sizeof buf, &report));
        char wanted[64];
        (void)snprintf(wanted, sizeof wanted, "\"fault_str\":\"%s\"",
                        dq_runtime_fault_str((dq_runtime_fault)fault));
        CHECK(strstr(buf, wanted) != NULL);
    }
}

TEST_CASE(test_live_report_truncation) {
    dq_report report;
    memset(&report, 0, sizeof report);
    report.result = "incomplete";
    char tiny[24];
    CHECK(!dq_report_write(tiny, sizeof tiny, &report));
    CHECK(tiny[sizeof tiny - 1] == '\0');
    CHECK(!dq_report_write(NULL, 64, &report));
    CHECK(!dq_report_write(tiny, 0, &report));
}

TEST_CASE(test_live_update_vocabulary) {
    CHECK_EQ_STR(dq_update_status_name(DQ_UPDATE_UP_TO_DATE), "up-to-date");
    CHECK_EQ_STR(dq_update_status_name(DQ_UPDATE_AVAILABLE),
                 "update-available");
    CHECK_EQ_STR(dq_update_status_name(DQ_UPDATE_OLDER), "older");
    CHECK_EQ_STR(dq_update_status_name(DQ_UPDATE_MANIFEST_INVALID),
                 "manifest-invalid");
    for (int i = 0; i <= 99; i++) {
        CHECK(is_clean_token(dq_update_status_name((dq_update_status)i)));
    }
}

void test_research_log_all(void) {
    test_live_diag_vocabulary();
    test_live_fault_vocabulary();
    test_live_report_keys();
    test_live_smoke_fault_names();
    test_live_report_truncation();
    test_live_update_vocabulary();
}
