#include "dqix3ds/trace.h"

#include "dqix3ds/json.h"
#include "dqix3ds/report_digest.h"

#include <string.h>

const char *dq_trace_result_str(dq_trace_result result) {
    switch (result) {
    case DQ_TRACE_OK:
        return "ok";
    case DQ_TRACE_NULL_INPUT:
        return "null-input";
    case DQ_TRACE_NULL_OUTPUT:
        return "null-output";
    case DQ_TRACE_OUTPUT_TOO_SMALL:
        return "output-too-small";
    case DQ_TRACE_NO_BUILD_ID:
        return "no-build-id";
    case DQ_TRACE_NO_WORKLOAD:
        return "no-workload";
    case DQ_TRACE_NO_MODEL:
        return "no-model";
    case DQ_TRACE_NO_LAUNCH:
        return "no-launch";
    case DQ_TRACE_NO_DISPLAY_MODE:
        return "no-display-mode";
    case DQ_TRACE_NO_MEMORY_MODE:
        return "no-memory-mode";
    case DQ_TRACE_NO_FRAMES:
        return "no-frames";
    case DQ_TRACE_NO_RENDER_DIGEST:
        return "no-render-digest";
    case DQ_TRACE_BAD_DIGEST:
        return "bad-digest";
    case DQ_TRACE_WRITE_FAILED:
        return "write-failed";
    case DQ_TRACE_INCOMPLETE_RUN:
        return "incomplete-run";
    }
    return "unknown";
}

const char *dq_trace_memory_mode(uint32_t app_mem_kb) {
    /* The four application-memory sizes an application can be given; a
     * measured value outside them is refused, never rounded. */
    switch (app_mem_kb) {
    case 126976u: /* 124 MiB */
        return "124MB";
    case 81920u: /* 80 MiB */
        return "80MB";
    case 65536u: /* 64 MiB */
        return "64MB";
    case 32768u: /* 32 MiB */
        return "32MB";
    default:
        return NULL;
    }
}

const char *dq_trace_clock_mode(bool is_new3ds, bool speedup_enabled) {
    /* The gate's own derivation for the report: speedup only exists on a
     * New 3DS, and only then does the work rate reach 804 MHz. */
    return (is_new3ds && speedup_enabled) ? "804MHz" : "268MHz";
}

static bool text(const char *value) {
    return value != NULL && value[0] != '\0';
}

static bool digest_ok(const char *value) {
    return dq_report_digest_hex_ok(value);
}

dq_trace_result dq_trace_write(char *out, size_t cap, const dq_trace_input *in) {
    if (out == NULL) {
        return DQ_TRACE_NULL_OUTPUT;
    }
    out[0] = '\0';
    if (cap == 0) {
        return DQ_TRACE_OUTPUT_TOO_SMALL;
    }
    if (in == NULL) {
        return DQ_TRACE_NULL_INPUT;
    }
    if (!text(in->build_id)) {
        return DQ_TRACE_NO_BUILD_ID;
    }
    if (!text(in->workload)) {
        return DQ_TRACE_NO_WORKLOAD;
    }
    if (in->frames == 0) {
        return DQ_TRACE_NO_FRAMES;
    }
    if (!text(in->model)) {
        return DQ_TRACE_NO_MODEL;
    }
    if (!text(in->launch)) {
        return DQ_TRACE_NO_LAUNCH;
    }
    if (!text(in->display_mode)) {
        return DQ_TRACE_NO_DISPLAY_MODE;
    }
    const char *memory_mode = dq_trace_memory_mode(in->app_mem_kb);
    if (memory_mode == NULL) {
        return DQ_TRACE_NO_MEMORY_MODE;
    }
    if (!text(in->render_digest)) {
        return DQ_TRACE_NO_RENDER_DIGEST;
    }
    if (!digest_ok(in->render_digest)) {
        return DQ_TRACE_BAD_DIGEST;
    }
    if (text(in->cpu_digest) && !digest_ok(in->cpu_digest)) {
        return DQ_TRACE_BAD_DIGEST;
    }
    if (text(in->memory_digest) && !digest_ok(in->memory_digest)) {
        return DQ_TRACE_BAD_DIGEST;
    }

    dq_json json;
    dq_json_init(&json, out, cap);
    dq_json_obj_begin(&json, NULL);
    dq_json_u32(&json, "schema", DQ_TRACE_SCHEMA);
    dq_json_str(&json, "kind", DQ_TRACE_KIND);
    dq_json_str(&json, "tool", DQ_TRACE_TOOL);
    dq_json_str(&json, "build_id", in->build_id);
    dq_json_str(&json, "workload", in->workload);

    dq_json_obj_begin(&json, "device");
    dq_json_str(&json, "model", in->model);
    dq_json_str(&json, "launch", in->launch);
    dq_json_str(&json, "memory_mode", memory_mode);
    dq_json_str(&json, "clock_mode",
                dq_trace_clock_mode(in->is_new3ds, in->speedup_enabled));
    dq_json_str(&json, "display_mode", in->display_mode);
    dq_json_obj_end(&json);

    dq_json_u32(&json, "frames", in->frames);

    dq_json_obj_begin(&json, "digests");
    if (text(in->cpu_digest)) {
        dq_json_str(&json, "cpu", in->cpu_digest);
    }
    if (text(in->memory_digest)) {
        dq_json_str(&json, "memory", in->memory_digest);
    }
    dq_json_str(&json, "render", in->render_digest);
    dq_json_obj_end(&json);

    dq_json_obj_end(&json);
    if (!dq_json_ok(&json)) {
        /* Never leave a truncated document behind. */
        out[0] = '\0';
        return DQ_TRACE_OUTPUT_TOO_SMALL;
    }
    return DQ_TRACE_OK;
}
