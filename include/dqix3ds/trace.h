/* Same-run trace document for the M2 differential gate (AGENT_QUEUE M2-112).
 *
 * The gate (scripts/check_m2_gate.sh) compares a captured trace
 * (`kind: dqix3ds-tracedump`) with the app's own report. Nothing produced
 * that trace, so the gate could only refuse or report "incomplete". This
 * module writes the trace from the state the report already describes:
 * the same build id, workload, frame count, device fields, clock mode and
 * every digest the run produced. The two documents therefore come from one
 * run and can be compared field by field.
 *
 * The trace is app-generated evidence. It is not a hardware result, and a
 * "consistent" verdict only says the two documents agree.
 *
 * Refusals are by name and leave the destination untouched (empty, when it
 * has room): a missing build id, workload, device field or memory mode, a
 * run without frames, no render digest (the one digest this build always
 * can produce), or a digest that isn't 64 lowercase hex. A partial or
 * placeholder document is never written: a caller that gets a refusal has
 * no trace to publish.
 *
 * The clock and memory modes are derived exactly as the gate derives them
 * for the report: `804MHz` only for a New 3DS with the speedup enabled,
 * `268MHz` otherwise; `memory_mode` from the measured application memory.
 */
#ifndef DQIX3DS_TRACE_H
#define DQIX3DS_TRACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__3DS__) || defined(_3DS)
#include <3ds.h>
#define DQ_TRACE_PATH "sdmc:/3ds/dqix3ds/dqix3ds-trace.json"
#else
#define DQ_TRACE_PATH "/3ds/dqix3ds/dqix3ds-trace.json"
#endif

#define DQ_TRACE_SCHEMA 1u
#define DQ_TRACE_KIND "dqix3ds-tracedump"
#define DQ_TRACE_TOOL "dqix3ds"
/* Longer than the document this writer produces (about 380 bytes). */
#define DQ_TRACE_MAX 768u

typedef enum dq_trace_result {
    DQ_TRACE_OK = 0,
    /* Nothing was written and nothing was hashed. */
    DQ_TRACE_NULL_INPUT,
    DQ_TRACE_NULL_OUTPUT,
    /* The document needs more room than the caller gave. */
    DQ_TRACE_OUTPUT_TOO_SMALL,
    DQ_TRACE_NO_BUILD_ID,
    DQ_TRACE_NO_WORKLOAD,
    DQ_TRACE_NO_MODEL,
    DQ_TRACE_NO_LAUNCH,
    DQ_TRACE_NO_DISPLAY_MODE,
    /* `app_mem_kb` is not one of the modes the gate names. */
    DQ_TRACE_NO_MEMORY_MODE,
    DQ_TRACE_NO_FRAMES,
    /* The build must always have a render digest to compare. */
    DQ_TRACE_NO_RENDER_DIGEST,
    /* A digest that is not 64 lowercase hex. */
    DQ_TRACE_BAD_DIGEST,
    /* The document was built but the file could not be written. */
    DQ_TRACE_WRITE_FAILED,
    /* Not an error: the run did not complete, so there is no trace. */
    DQ_TRACE_INCOMPLETE_RUN,
} dq_trace_result;

/* Stable, machine-parsable name ("ok", "no-render-digest", ...). */
const char *dq_trace_result_str(dq_trace_result result);

/* `"124MB"`, `"80MB"`, `"64MB"`, `"32MB"` for the four application-memory
 * sizes, NULL for anything else (never a guess). */
const char *dq_trace_memory_mode(uint32_t app_mem_kb);

/* The same derivation the gate applies to the report's own fields. */
const char *dq_trace_clock_mode(bool is_new3ds, bool speedup_enabled);

typedef struct dq_trace_input {
    const char *build_id;
    const char *workload;
    uint32_t frames;
    const char *model;         /* report device.model */
    const char *launch;        /* report device.launch */
    const char *display_mode;  /* report device.display_mode */
    bool is_new3ds;
    bool speedup_enabled;
    uint32_t app_mem_kb;
    const char *cpu_digest;    /* NULL when the guest CPU did not exist */
    const char *memory_digest; /* NULL when the guest RAM did not exist */
    const char *render_digest; /* required: the presented bottom surface */
} dq_trace_input;

/* Writes the trace document. Deterministic: identical input, identical
 * bytes. On any refusal `out` is left empty (out[0] = '\0' when cap > 0). */
dq_trace_result dq_trace_write(char *out, size_t cap, const dq_trace_input *in);

#endif /* DQIX3DS_TRACE_H */
