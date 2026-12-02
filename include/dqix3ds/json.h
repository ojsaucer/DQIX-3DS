/* Bounded, allocation-free JSON writer for on-device reports.
 *
 * Reports must be produced by the console itself (AGENTS.md section 5), so this
 * writer never allocates, never uses printf (soft-float formatting on ARM11 is
 * both slow and locale-dependent) and always leaves a NUL-terminated buffer.
 * Truncation is flagged rather than silently producing invalid JSON.
 */
#ifndef DQIX3DS_JSON_H
#define DQIX3DS_JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DQ_JSON_MAX_DEPTH 16

typedef struct dq_json {
    char *buf;
    size_t cap;
    size_t len;
    uint32_t depth;
    bool truncated;
    bool need_comma[DQ_JSON_MAX_DEPTH];
} dq_json;

void dq_json_init(dq_json *json, char *buf, size_t cap);

/* Containers. A container that does not fit still tracks depth so the
 * emitted prefix stays syntactically consistent up to the truncation point. */
void dq_json_obj_begin(dq_json *json, const char *key);
void dq_json_obj_end(dq_json *json);
void dq_json_arr_begin(dq_json *json, const char *key);
void dq_json_arr_end(dq_json *json);

/* Scalars. key == NULL emits a bare array element. */
void dq_json_str(dq_json *json, const char *key, const char *value);
void dq_json_u32(dq_json *json, const char *key, uint32_t value);
void dq_json_u64(dq_json *json, const char *key, uint64_t value);
void dq_json_i64(dq_json *json, const char *key, int64_t value);
void dq_json_bool(dq_json *json, const char *key, bool value);
/* Fixed three-decimal rendering of a Q16.16 value, e.g. 1.500. */
void dq_json_q16_3(dq_json *json, const char *key, uint32_t q16);
/* Preformatted number/object emitted verbatim; caller guarantees validity. */
void dq_json_raw(dq_json *json, const char *key, const char *text);

/* True when the whole document fits. */
bool dq_json_ok(const dq_json *json);

#endif /* DQIX3DS_JSON_H */
