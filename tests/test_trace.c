#include "dqix3ds/report_digest.h"
#include "dqix3ds/trace.h"
#include "harness.h"

#include <string.h>

/* Known-answer digests from tests/test_report_digest.c (computed once with
 * an independent SHA-256). They only pin the document's format, not any
 * device or game behaviour. */
static const char CPU_HEX[] =
    "053da3172b603071a88436f8c4caf0d1d65ee8479f071216d21516e1babffde0";
static const char MEMORY_HEX[] =
    "957ab7fce81b1d27dd8a4af6ec0da455be4134b755bf9bff84b06abe61c51c59";
static const char RENDER_HEX[] =
    "15d2358696539d2caa295c932c7361a2abd8a1c71b4716df95ffdd93920063c0";

/* The document this writer produces for the fixture below, byte for byte. */
static const char EXPECTED[] =
    "{\"schema\":1,\"kind\":\"dqix3ds-tracedump\",\"tool\":\"dqix3ds\","
    "\"build_id\":\"m2-2026-12-05.1\","
    "\"workload\":\"synthetic-4:3-pattern-600f\","
    "\"device\":{\"model\":\"new3ds_xl\",\"launch\":\"cia\","
    "\"memory_mode\":\"124MB\",\"clock_mode\":\"804MHz\","
    "\"display_mode\":\"top-console/bottom-rgb565\"},"
    "\"frames\":600,"
    "\"digests\":{\"render\":\"15d2358696539d2caa295c932c7361a2abd8a1c71b"
    "4716df95ffdd93920063c0\"}}";

static void fill(dq_trace_input *in) {
    memset(in, 0, sizeof *in);
    in->build_id = "m2-2026-12-05.1";
    in->workload = "synthetic-4:3-pattern-600f";
    in->frames = 600;
    in->model = "new3ds_xl";
    in->launch = "cia";
    in->display_mode = "top-console/bottom-rgb565";
    in->is_new3ds = true;
    in->speedup_enabled = true;
    in->app_mem_kb = 126976;
    in->render_digest = RENDER_HEX;
}

TEST_CASE(test_document_shape) {
    dq_trace_input in;
    fill(&in);
    char buffer[DQ_TRACE_MAX];
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in), DQ_TRACE_OK);
    CHECK_EQ_STR(buffer, EXPECTED);
    CHECK(strchr(buffer, '{') == buffer);
    CHECK(buffer[strlen(buffer) - 1u] == '}');
    CHECK(strstr(buffer, "\"device\":{") != NULL);
    CHECK(strstr(buffer, "},\"frames\":600,") != NULL);
}

TEST_CASE(test_determinism) {
    dq_trace_input in;
    fill(&in);
    char first[DQ_TRACE_MAX];
    char second[DQ_TRACE_MAX];
    CHECK_EQ_INT(dq_trace_write(first, sizeof first, &in), DQ_TRACE_OK);
    CHECK_EQ_INT(dq_trace_write(second, sizeof second, &in), DQ_TRACE_OK);
    CHECK_EQ_STR(first, second);
    /* Distinct storage, compared as pointers: an array comparison warns
     * under GCC and would read as an intent this check does not have. */
    CHECK((const void *)first != (const void *)second);
}

TEST_CASE(test_optional_digests) {
    dq_trace_input in;
    fill(&in);
    in.cpu_digest = CPU_HEX;
    in.memory_digest = MEMORY_HEX;
    char buffer[DQ_TRACE_MAX];
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in), DQ_TRACE_OK);
    CHECK(strstr(buffer, "\"digests\":{\"cpu\":") != NULL);
    CHECK(strstr(buffer, "\"memory\":") != NULL);
    CHECK(strstr(buffer, "\"render\":") != NULL);
    /* Order is cpu, memory, render, so the field layout is pinned. */
    CHECK(strstr(buffer, "\"cpu\":") < strstr(buffer, "\"memory\":"));
    CHECK(strstr(buffer, "\"memory\":") < strstr(buffer, "\"render\":"));

    /* Only the render digest is required: the other two are simply absent. */
    fill(&in);
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in), DQ_TRACE_OK);
    CHECK(strstr(buffer, "\"cpu\":") == NULL);
    CHECK(strstr(buffer, "\"memory\":") == NULL);
}

TEST_CASE(test_refusals) {
    dq_trace_input in;
    char buffer[DQ_TRACE_MAX];

    fill(&in);
    in.build_id = NULL;
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in),
                 DQ_TRACE_NO_BUILD_ID);
    CHECK_EQ_STR(buffer, "");

    fill(&in);
    in.workload = "";
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in),
                 DQ_TRACE_NO_WORKLOAD);
    CHECK_EQ_STR(buffer, "");

    fill(&in);
    in.frames = 0;
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in), DQ_TRACE_NO_FRAMES);
    CHECK_EQ_STR(buffer, "");

    fill(&in);
    in.model = NULL;
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in), DQ_TRACE_NO_MODEL);
    CHECK_EQ_STR(buffer, "");

    fill(&in);
    in.launch = NULL;
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in), DQ_TRACE_NO_LAUNCH);
    CHECK_EQ_STR(buffer, "");

    fill(&in);
    in.display_mode = NULL;
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in),
                 DQ_TRACE_NO_DISPLAY_MODE);
    CHECK_EQ_STR(buffer, "");

    fill(&in);
    in.render_digest = NULL;
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in),
                 DQ_TRACE_NO_RENDER_DIGEST);
    CHECK_EQ_STR(buffer, "");

    fill(&in);
    in.render_digest = "abcdef";
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in),
                 DQ_TRACE_BAD_DIGEST);
    CHECK_EQ_STR(buffer, "");

    fill(&in);
    in.cpu_digest = "ABCDEF";
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in),
                 DQ_TRACE_BAD_DIGEST);

    fill(&in);
    in.memory_digest = "zz";
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in),
                 DQ_TRACE_BAD_DIGEST);
}

TEST_CASE(test_memory_mode) {
    CHECK_EQ_STR(dq_trace_memory_mode(126976u), "124MB");
    CHECK_EQ_STR(dq_trace_memory_mode(81920u), "80MB");
    CHECK_EQ_STR(dq_trace_memory_mode(65536u), "64MB");
    CHECK_EQ_STR(dq_trace_memory_mode(32768u), "32MB");
    /* Anything else is refused, never rounded to a nearby mode. */
    CHECK(dq_trace_memory_mode(126975u) == NULL);
    CHECK(dq_trace_memory_mode(0u) == NULL);
    CHECK(dq_trace_memory_mode(98304u) == NULL);

    dq_trace_input in;
    fill(&in);
    char buffer[DQ_TRACE_MAX];
    in.app_mem_kb = 98304u;
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, &in),
                 DQ_TRACE_NO_MEMORY_MODE);
    CHECK_EQ_STR(buffer, "");
}

TEST_CASE(test_clock_mode) {
    CHECK_EQ_STR(dq_trace_clock_mode(true, true), "804MHz");
    CHECK_EQ_STR(dq_trace_clock_mode(true, false), "268MHz");
    CHECK_EQ_STR(dq_trace_clock_mode(false, true), "268MHz");
    CHECK_EQ_STR(dq_trace_clock_mode(false, false), "268MHz");
}

TEST_CASE(test_buffers) {
    dq_trace_input in;
    fill(&in);
    char buffer[DQ_TRACE_MAX];

    /* A buffer that cannot hold the document is refused, not truncated. */
    char small[32];
    CHECK_EQ_INT(dq_trace_write(small, sizeof small, &in),
                 DQ_TRACE_OUTPUT_TOO_SMALL);
    CHECK_EQ_STR(small, "");

    CHECK_EQ_INT(dq_trace_write(buffer, 0, &in), DQ_TRACE_OUTPUT_TOO_SMALL);
    CHECK_EQ_INT(dq_trace_write(NULL, sizeof buffer, &in),
                 DQ_TRACE_NULL_OUTPUT);
    CHECK_EQ_INT(dq_trace_write(buffer, sizeof buffer, NULL),
                 DQ_TRACE_NULL_INPUT);
    CHECK_EQ_STR(buffer, "");
}

TEST_CASE(test_result_str) {
    CHECK_EQ_STR(dq_trace_result_str(DQ_TRACE_OK), "ok");
    CHECK_EQ_STR(dq_trace_result_str(DQ_TRACE_NO_RENDER_DIGEST),
                 "no-render-digest");
    CHECK_EQ_STR(dq_trace_result_str(DQ_TRACE_OUTPUT_TOO_SMALL),
                 "output-too-small");
    CHECK_EQ_STR(dq_trace_result_str(DQ_TRACE_INCOMPLETE_RUN),
                 "incomplete-run");
    CHECK_EQ_STR(dq_trace_result_str((dq_trace_result)99), "unknown");
}

void test_trace_all(void) {
    test_document_shape();
    test_determinism();
    test_optional_digests();
    test_refusals();
    test_memory_mode();
    test_clock_mode();
    test_buffers();
    test_result_str();
}
