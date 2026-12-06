/* State digests for the first-town differential gate (AGENT_QUEUE M2-111).
 *
 * The gate (scripts/check_m2_gate.sh) compares a captured trace's optional
 * `digests{cpu,memory,render}` with the app report's. Each value is exactly
 * 64 lowercase hexadecimal characters (SHA-256), which is the gate's format.
 *
 * A digest proves that the same state produced the same bytes. It does not
 * prove the state is correct: equal digests are state equality, not a gameplay
 * result, and no verdict built on them is hardware evidence.
 *
 * The three definitions:
 *
 *   cpu     the 45 guest CPU words, field by field (r[16], cpsr,
 *           banked_sp[6], banked_lr[6], banked_spsr[6], r8_12_user[5],
 *           r8_12_fiq[5]), each written as 4 little-endian bytes, so host
 *           struct padding is never hashed. Refused when the CPSR mode is not
 *           one ARM defines (a zeroed state has mode 0).
 *   memory  every 16th 32-bit word of the guest RAM window, starting at the
 *           first word, each written as 4 little-endian bytes (the smoke
 *           mem_hash window's sampling, hashed instead of folded). A trailing
 *           partial word is ignored.
 *   render  the presented bottom-screen surface, 320x240 RGB565 pixels in
 *           row-major order (the buffer dq_display_present_bottom blits),
 *           each written as 2 little-endian bytes.
 *
 * Every digest is deterministic: hashing the same state twice gives the same
 * hex. Output is NUL-terminated (DQ_SHA256_HEX + 1 bytes), and on any
 * refusal the destination is left empty (out[0] = '\0'), so a caller emits no
 * key rather than a made-up value.
 */
#ifndef DQIX3DS_REPORT_DIGEST_H
#define DQIX3DS_REPORT_DIGEST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/sha256.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum dq_digest_result {
    DQ_DIGEST_OK = 0,
    /* `out` is NULL; nothing was written and nothing was hashed. */
    DQ_DIGEST_NULL_OUTPUT,
    /* No CPU state, or a CPSR mode ARM does not define. */
    DQ_DIGEST_NO_CPU,
    /* No RAM window, or fewer than one 32-bit word. */
    DQ_DIGEST_NO_MEMORY,
    /* No pixels to hash. */
    DQ_DIGEST_NO_PIXELS,
} dq_digest_result;

/* Stable, machine-parsable name ("ok", "no-cpu", ...): no space or
 * punctuation, so a captured line can be grepped. */
const char *dq_digest_result_str(dq_digest_result result);

/* True for exactly 64 lowercase hexadecimal characters and then a NUL, the
 * gate's digest format. */
bool dq_report_digest_hex_ok(const char *hex);

dq_digest_result dq_report_digest_cpu(const dq_guest_cpu *cpu,
                                     char out[DQ_SHA256_HEX + 1]);

dq_digest_result dq_report_digest_memory(const void *ram, size_t bytes,
                                        char out[DQ_SHA256_HEX + 1]);

dq_digest_result dq_report_digest_rgb565(const uint16_t *pixels, size_t count,
                                        char out[DQ_SHA256_HEX + 1]);

/* Pointers to digests the report should carry; NULL means "not computed", and
 * report.c then leaves that key absent so the document stays byte-identical to
 * a run without digests. */
typedef struct dq_report_digests {
    const char *cpu;
    const char *memory;
    const char *render;
} dq_report_digests;

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_REPORT_DIGEST_H */
