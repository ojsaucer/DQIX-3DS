/* Versioned save-state of the guest execution state.
 *
 * Serializes exactly what is needed to resume in an identical runtime: the
 * guest CPU's 45 architectural words, the runtime's call-return stack (depth
 * and return PCs) and which registered bank was active. It is not a game
 * save, and it is not a whole-machine snapshot.
 *
 * Blob layout (little-endian; every header field is a uint32):
 *
 *   offset  size  field
 *   0x00    4     magic   "DQSS" (0x53535144)
 *   0x04    4     version DQ_SAVESTATE_VERSION
 *   0x08    4     flags   must equal DQ_SAVESTATE_FLAGS
 *   0x0c    4     cpu_bytes   always DQ_CPU_ABI_BYTES (180)
 *   0x10    4     return_depth
 *   0x14    4     bank_id_len (bytes, no NUL; 0 = no active bank)
 *   0x18    4     payload_bytes (cpu_bytes + depth*4 + bank_id_len)
 *   0x1c    4     total_bytes   (DQ_SAVESTATE_HEADER_BYTES + payload)
 *   0x20    4     crc32   IEEE CRC-32 over bytes [0x00,0x20) + payload
 *   0x24    ...   payload: the 45 CPU words in declaration order, then the
 *                 return PCs from the bottom of the stack, then the active
 *                 bank's id bytes
 *
 * The CPU words are written field by field (`r[16]`, `cpsr`,
 * `banked_sp[6]`, `banked_lr[6]`, `banked_spsr[6]`, `r8_12_user[5]`,
 * `r8_12_fiq[5]`) in this module, so the blob never depends on host struct
 * padding. Reading rebuilds the same fields and proves the reconstructed
 * CPSR mode is legal before touching the runtime.
 *
 * The active bank is stored by id, never by pointer: a restore refuses an id
 * the target runtime has not registered (`unknown-bank`), because a bank is a
 * link-time object this format cannot carry.
 *
 * Not serialized, and not claimed: guest RAM/bus contents, DS I/O, palette or
 * OAM, the instruction budget and counters, fault diagnostics, and pending
 * events. The runtime has no pending-event representation, so there is
 * nothing to save and none is invented. A blob is deterministic: writing the
 * same runtime twice produces identical bytes.
 */
#ifndef DQIX3DS_SAVESTATE_H
#define DQIX3DS_SAVESTATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/generated_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_SAVESTATE_MAGIC 0x53535144u /* "DQSS" */
#define DQ_SAVESTATE_VERSION 1u
#define DQ_SAVESTATE_FLAGS 1u
#define DQ_SAVESTATE_HEADER_BYTES 36u
/* Longest bank id a blob can carry; longer ids are refused, never cut. */
#define DQ_SAVESTATE_BANK_ID_MAX 32u

typedef enum dq_savestate_result {
    DQ_SAVESTATE_OK = 0,
    /* No runtime, or a runtime without a CPU state. */
    DQ_SAVESTATE_NULL_RUNTIME,
    /* The destination pointer is NULL. */
    DQ_SAVESTATE_NULL_OUTPUT,
    /* `cap` is smaller than the blob; `written` receives the needed size. */
    DQ_SAVESTATE_OUTPUT_TOO_SMALL,
    /* The runtime's CPU is not in a legal ARM mode. */
    DQ_SAVESTATE_UNINITIALIZED_CPU,
    /* The active bank's id is longer than DQ_SAVESTATE_BANK_ID_MAX. */
    DQ_SAVESTATE_BANK_ID_LONG,
    /* Input smaller than the fixed header, or header fields disagree. */
    DQ_SAVESTATE_BAD_SIZE,
    /* Unknown magic. */
    DQ_SAVESTATE_BAD_MAGIC,
    /* A version this module does not read. */
    DQ_SAVESTATE_BAD_VERSION,
    /* Flag words differ: a layout this module does not read. */
    DQ_SAVESTATE_BAD_FLAGS,
    /* `size` is smaller than the header's total_bytes. */
    DQ_SAVESTATE_TRUNCATED,
    /* `size` is larger than the header's total_bytes. */
    DQ_SAVESTATE_TRAILING,
    /* The CRC-32 does not match the bytes. */
    DQ_SAVESTATE_BAD_CRC,
    /* The stored CPU CPSR is not in a legal ARM mode. */
    DQ_SAVESTATE_BAD_CPU_STATE,
    /* The stored active bank id is not registered in this runtime. */
    DQ_SAVESTATE_UNKNOWN_BANK,
} dq_savestate_result;

/* Stable, machine-parsable names ("ok", "unknown-bank", ...): no space or
 * punctuation, so a captured line can be grepped. */
const char *dq_savestate_result_str(dq_savestate_result result);

/* Bytes `rt` needs, or 0 for a NULL runtime, a runtime without CPU state,
 * an uninitialized CPU, an over-deep return stack or an over-long bank id.
 * Never writes. */
size_t dq_savestate_size(const dq_runtime *rt);

/* Writes one blob. `*written` receives the bytes produced on success, and
 * the needed size on DQ_SAVESTATE_OUTPUT_TOO_SMALL; it is left untouched on
 * every other refusal, and no byte of `out` is changed on refusal. */
dq_savestate_result dq_savestate_write(const dq_runtime *rt, void *out,
                                       size_t cap, size_t *written);

/* Validates the whole blob before changing anything, then restores the CPU
 * words, the return stack and the active bank. On any refusal `rt` is
 * unchanged. A saved blob with no active bank clears the active bank but
 * keeps the registrations. */
dq_savestate_result dq_savestate_read(dq_runtime *rt, const void *in,
                                      size_t size);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_SAVESTATE_H */
