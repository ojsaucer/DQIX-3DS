/* Differential between a native execution tuple and a melonDS savestate.
 *
 * Priority 10: the oracle side is `dq_mln` (state reader, measured values in
 * TASKS.md CTR-223); this module compares a *native* tuple against it and says
 * what a difference means instead of tuning the comparison until it matches:
 *
 *   - pc differs          -> the runs are at different execution points, and a
 *                            memory comparison is meaningless;
 *   - cpsr differs        -> same pc, different mode or flags: also a different
 *                            execution state;
 *   - RAM extents differ  -> not comparable as a digest. A digest over a
 *                            different byte range is a different question, so it
 *                            is reported as such rather than as a mismatch;
 *   - digest differs      -> same execution point, different memory contents.
 *
 * The native side must state the RAM extent it hashed. The melonDS side is
 * DQ_MLN_MAIN_RAM_SIZE (16 MiB, melonDS MainRAMMaxSize in 1.1).
 */
#ifndef DQIX3DS_ORACLE_H
#define DQIX3DS_ORACLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/mln_state.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dq_oracle_native {
    uint32_t pc;
    uint32_t cpsr;
    uint32_t ram_digest; /* FNV-1a 32-bit, the same function dq_mln uses */
    uint32_t ram_size;   /* bytes the native digest covers */
    bool has_ram;        /* false: no native RAM digest was supplied */
} dq_oracle_native;

typedef enum dq_oracle_field {
    DQ_ORACLE_MATCH = 0,
    DQ_ORACLE_MISMATCH,
    DQ_ORACLE_NOT_COMPARABLE
} dq_oracle_field;

typedef struct dq_oracle_diff {
    uint32_t state_pc;
    uint32_t state_cpsr;
    uint32_t state_digest;
    dq_oracle_field pc;
    dq_oracle_field cpsr;
    dq_oracle_field ram;
    /* One of the fixed meanings listed above, never a verdict about gameplay. */
    const char *meaning;
} dq_oracle_diff;

/* ── The native half: r[15]/cpsr from a native savestate blob ──────────
 *
 * Layout from include/dqix3ds/savestate.h (which is the format's only
 * definition): header 0x00 magic "DQSS", 0x04 version, 0x08 flags, 0x0C
 * cpu_bytes, 0x10 return_depth, 0x14 bank_id_len, 0x18 payload_bytes, 0x1C
 * total_bytes, 0x20 CRC-32 (IEEE) over bytes [0x00,0x20) plus the payload. The
 * payload starts at 0x24 with the 45 CPU words in declaration order, so r[15]
 * is the word at 0x24 + 15*4 and cpsr at 0x24 + 16*4.
 *
 * The digest is left out (has_ram stays false): this format deliberately does
 * not carry guest RAM, so a RAM digest has to come from whatever owns the
 * memory rather than from the blob. */
typedef enum dq_oracle_blob_result {
    DQ_ORACLE_BLOB_OK = 0,
    DQ_ORACLE_BLOB_SHORT,     /* smaller than the header's total_bytes */
    DQ_ORACLE_BLOB_MAGIC,     /* not "DQSS" */
    DQ_ORACLE_BLOB_VERSION,   /* a version this build does not read */
    DQ_ORACLE_BLOB_FLAGS,     /* flag word differs */
    DQ_ORACLE_BLOB_CPU_BYTES, /* cpu_bytes is not the ARM ABI's 180 */
    DQ_ORACLE_BLOB_SIZE,      /* header sizes disagree with each other */
    DQ_ORACLE_BLOB_CRC        /* stored CRC does not match the bytes */
} dq_oracle_blob_result;

const char *dq_oracle_blob_result_name(dq_oracle_blob_result result);

bool dq_oracle_native_from_savestate(const void *blob, size_t size,
                                     dq_oracle_native *out,
                                     dq_oracle_blob_result *result);

/* Compares a parsed state with the native tuple. Fails only when the state
 * itself cannot supply pc/cpsr or the MainRAM digest (see `error`). */
bool dq_oracle_compare(const dq_mln *state, const dq_oracle_native *native,
                       dq_oracle_diff *out, dq_mln_error *error);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_ORACLE_H */
