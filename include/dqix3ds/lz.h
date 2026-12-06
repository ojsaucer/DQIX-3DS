/* LZ decompression: the LZ10 stream, and the overlay encoding it cannot be.
 *
 * LZ10 is the GBA-BIOS encoding `tools/l5compress.py` documents: a flags
 * byte, eight operations, each either a literal or a back reference
 * (distance `((b0 & 0x0F) << 8 | b1) + 1`, length `(b0 >> 4) + 3`). It is
 * the encoding of the GPC2 archive entries, whose owner `--verify` run
 * decoded 43,510 of them with 0 failures; it is not the overlay encoding.
 *
 * The ARM9 overlays are stored in BLZ (`docs/re/ROM_INVENTORY.md`, CTR-081),
 * and this module does **not** decode BLZ: the owner's dump has no stored
 * overlay bytes left (dsd wrote only its decompressed output), and dsd's
 * output alone does not describe the stream, so any BLZ decoder written
 * here would be unverified. `dq_lz_blz_supported()` says so by name
 * instead of guessing.
 *
 * Every decode is bounded twice: by the caller's output capacity and by the
 * documented block cap. Malformed input is refused by name, never
 * truncated into a plausible-looking buffer.
 */
#ifndef DQIX3DS_LZ_H
#define DQIX3DS_LZ_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* `tools/l5compress.py` MAX_BLOCK: no block claims a larger expansion. */
#define DQ_LZ10_MAX_OUTPUT 0x08000000u

typedef enum dq_lz_result {
    DQ_LZ_OK = 0,
    /* A null pointer from the caller: nothing was read or written. */
    DQ_LZ_NULL,
    /* An empty stream is not a valid block. */
    DQ_LZ_EMPTY_INPUT,
    /* A zero output capacity cannot prove anything about the stream. */
    DQ_LZ_EMPTY_OUTPUT,
    /* The caller's capacity is smaller than the stream's own length. */
    DQ_LZ_OUTPUT_TOO_SMALL,
    /* A flags byte is missing where the stream says one follows. */
    DQ_LZ_TRUNCATED_FLAGS,
    /* A literal byte is missing. */
    DQ_LZ_TRUNCATED_LITERAL,
    /* One byte of a back-reference pair is missing. */
    DQ_LZ_TRUNCATED_REFERENCE,
    /* The distance reaches before the first decoded byte. */
    DQ_LZ_BAD_REFERENCE,
    /* The requested or implied expansion exceeds the documented cap. */
    DQ_LZ_UNBOUNDED,
} dq_lz_result;

/* Stable names: "ok", "null", "empty-input", "empty-output",
 * "output-too-small", "truncated-flags", "truncated-literal",
 * "truncated-reference", "bad-reference", "unbounded" (and "unknown" for a
 * value outside the enum). */
const char *dq_lz_result_name(dq_lz_result result);

/* Decodes one LZ10 stream and writes exactly `*written` bytes to `dst`.
 * `dst_capacity` is the caller's bound; a stream that needs more is refused
 * as `DQ_LZ_OUTPUT_TOO_SMALL` and nothing beyond the capacity is written. */
dq_lz_result dq_lz10_decompress(const uint8_t *src, size_t src_size,
                                uint8_t *dst, size_t dst_capacity,
                                size_t *written);

/* BLZ is the overlays' stored encoding and is not implemented here: the
 * format would be derived from dsd's decompressed output alone, which is not
 * evidence of the stream. Callers must treat a compressed overlay as a named
 * gap until the owner's stored bytes and a decoder can be checked. */
bool dq_lz_blz_supported(void);

#endif /* DQIX3DS_LZ_H */
