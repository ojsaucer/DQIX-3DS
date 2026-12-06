/* ARM9 overlay table: parse, validate, and say what each entry needs.
 *
 * The table is referenced by the ROM header (offset 0x50, size 0x54) and is
 * 35 records of 32 bytes, verified against the owner's USA dump by
 * `tools/dqixoverlay.py` (docs/re/OVERLAY_TABLE.md): ids exactly 0..34,
 * all 35 flagged compressed (bit 24), stored size equal to the FAT extent
 * and smaller than `ram_size` for 35/35, six distinct 4-aligned load bases
 * inside main RAM, and a non-empty word-aligned SInit range for 35/35 that
 * lies inside the loaded image.
 *
 * This module reads structural fields only and never loads overlay bytes.
 * A record that violates those invariants is refused by name; nothing is
 * clamped into a plausible map.
 *
 * Encoding and protection are facts from outside the table and are modelled
 * separately:
 *
 *   - the compressed overlays are stored in **BLZ**
 *     (docs/re/ROM_INVENTORY.md, CTR-081), which `dq_lz` does not decode;
 *   - overlay **29** is DS-Protect encrypted: dsd's log is the only record
 *     of it (`Decrypting DS Protect in arm9 overlay 29`), the table flags
 *     and `signed:` do not reveal it (CTR-081). The decryption step itself
 *     is not implemented, so a caller gets a named refusal.
 */
#ifndef DQIX3DS_OVERLAY_TABLE_H
#define DQIX3DS_OVERLAY_TABLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DQ_OVL_COUNT 35u
#define DQ_OVL_ENTRY_SIZE 32u
#define DQ_OVL_TABLE_SIZE (DQ_OVL_COUNT * DQ_OVL_ENTRY_SIZE)
#define DQ_OVL_COMPRESSED_BIT 0x01000000u
#define DQ_OVL_STORED_MASK 0x00FFFFFFu
#define DQ_OVL_RESERVED_MASK 0xFE000000u
/* DS main RAM window that every recorded load base lies in. */
#define DQ_OVL_MAIN_RAM_BASE 0x02000000u
#define DQ_OVL_MAIN_RAM_SIZE 0x00400000u
/* The only overlay dsd's log decrypts (CTR-081). */
#define DQ_OVL_PROTECTED_ID 29u

typedef struct dq_ovl_entry {
    uint32_t id;
    uint32_t ram_address;
    uint32_t ram_size;
    uint32_t bss_size;
    uint32_t sinit_start;
    uint32_t sinit_end;
    uint32_t file_id;
    uint32_t flags;
} dq_ovl_entry;

typedef struct dq_ovl_table {
    unsigned count;
    dq_ovl_entry entries[DQ_OVL_COUNT];
} dq_ovl_table;

typedef enum dq_ovl_result {
    DQ_OVL_OK = 0,
    /* A null buffer or output pointer. */
    DQ_OVL_NULL,
    /* The buffer is not one 35-entry table. */
    DQ_OVL_SIZE,
    /* `id` field differs from the record's index. */
    DQ_OVL_ID_ORDER,
    /* A reserved flag bit is set (only bit 24 and the size are defined). */
    DQ_OVL_RESERVED_FLAGS,
    /* A record with no loadable code. */
    DQ_OVL_EMPTY_RAM,
    /* A base outside main RAM or not 4-aligned. */
    DQ_OVL_BAD_LOAD,
    /* `file_id` outside 0..34 in a table with one file per id. */
    DQ_OVL_BAD_FILE,
    /* Stored size inconsistent with the compressed flag and `ram_size`. */
    DQ_OVL_STORED_SIZE,
    /* SInit range half-empty, misaligned, reversed, or outside the image. */
    DQ_OVL_BAD_SINIT,
} dq_ovl_result;

typedef enum dq_ovl_encoding {
    /* Stored bytes are the image: stored size equals `ram_size`. */
    DQ_OVL_ENCODING_RAW = 0,
    /* Stored bytes are BLZ, per docs/re/ROM_INVENTORY.md. */
    DQ_OVL_ENCODING_BLZ,
} dq_ovl_encoding;

typedef enum dq_ovl_protection {
    /* Not covered by dsd's recorded decryption. */
    DQ_OVL_PROTECTION_NONE = 0,
    /* The DS-Protect overlay dsd's log names. */
    DQ_OVL_PROTECTION_DS_PROTECT,
} dq_ovl_protection;

typedef enum dq_ovl_decode_result {
    DQ_OVL_DECODE_OK = 0,
    DQ_OVL_DECODE_NULL,
    /* The caller's buffer is smaller than the image. */
    DQ_OVL_DECODE_TOO_SMALL,
    /* Compressed (BLZ) entries: no decoder is implemented. */
    DQ_OVL_DECODE_UNSUPPORTED,
} dq_ovl_decode_result;

/* Stable names: "ok", "null", "size", "id-order", "reserved-flags",
 * "empty-ram", "bad-load", "bad-file", "stored-size", "bad-sinit" (and
 * "unknown" out of range). */
const char *dq_ovl_result_name(dq_ovl_result result);

/* "raw", "blz", "none", "ds-protect", "ok", "too-small", "unsupported"
 * for the three other enums (and "unknown" out of range). */
const char *dq_ovl_encoding_name(dq_ovl_encoding encoding);
const char *dq_ovl_protection_name(dq_ovl_protection protection);
const char *dq_ovl_decode_result_name(dq_ovl_decode_result result);

/* Parses one 1120-byte table (35 * 32, little-endian) and validates every
 * record. On any refusal `out` is left zeroed. */
dq_ovl_result dq_ovl_parse(const uint8_t *bytes, size_t size,
                           dq_ovl_table *out);

/* The record for `overlay_id`, or NULL outside 0..34 or before a parse. */
const dq_ovl_entry *dq_ovl_find(const dq_ovl_table *table,
                                uint32_t overlay_id);

/* Which encoding the stored bytes use, from the compressed flag. */
dq_ovl_encoding dq_ovl_encoding_of(const dq_ovl_entry *entry);

/* Which overlay DS-Protect covers, from dsd's recorded decryption. The
 * table itself does not say; an id outside that record is not claimed. */
dq_ovl_protection dq_ovl_protection_of(uint32_t overlay_id);

/* DS-Protect decryption is not implemented: no key path or verified
 * algorithm is recorded here, so this is a named refusal, never garbage. */
bool dq_ovl_decrypt_supported(void);

/* Raw entries are copied; compressed (BLZ) entries and DS-Protect
 * overlays are refused by name (`unsupported`), never decoded by guess. */
dq_ovl_decode_result dq_ovl_decode(const dq_ovl_entry *entry,
                                   const uint8_t *src, size_t src_size,
                                   uint8_t *dst, size_t dst_capacity);

#endif /* DQIX3DS_OVERLAY_TABLE_H */
