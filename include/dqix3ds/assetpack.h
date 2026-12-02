/* .dqx3 asset package: a validated, indexed container for host-extracted data.
 *
 * Design constraints (AGENTS.md section 6, M6):
 *  - produced on the host from the owner's ROM, never at runtime;
 *  - carries ROM SHA-1 so a package cannot be silently used with another dump;
 *  - 32-bit offsets: a package must fit an ARM11 SD stream window, and 64-bit
 *    offsets only add arithmetic cost and alignment hazards;
 *  - every entry is bounds-checked and CRC-verified on load;
 *  - fields are read byte-wise little-endian, so no struct padding, no
 *    unaligned access faults and no host/target endianness assumption.
 *
 * Layout (all little-endian):
 *   0x00 u32 magic 'DQX3'
 *   0x04 u16 version (1)
 *   0x06 u16 flags (bit 0: compressed entries present)
 *   0x08 u32 entry_count
 *   0x0C u32 header_size  (64 + entry_count * 24)
 *   0x10 u32 data_offset  (header_size aligned up to 16)
 *   0x14 u8  rom_sha1[20]
 *   0x28 u8  build_id[8]  (ASCII, NUL padded)
 *   0x30 u8  reserved[16]
 *   entries at 0x40, 24 bytes each:
 *     u32 name_hash (FNV-1a of the manifest path)
 *     u32 offset, u32 size (absolute in file), u32 crc32
 *     u16 type, u16 align_log2, u32 reserved
 */
#ifndef DQIX3DS_ASSETPACK_H
#define DQIX3DS_ASSETPACK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DQ_PACK_MAGIC 0x33585144u /* 'D','Q','X','3' little-endian */
#define DQ_PACK_VERSION 1u
#define DQ_PACK_HEADER_SIZE 64u
#define DQ_PACK_ENTRY_SIZE 24u
#define DQ_PACK_MAX_ENTRIES 65535u

typedef enum dq_asset_type {
    DQ_ASSET_BLOB = 0,
    DQ_ASSET_MESH = 1,
    DQ_ASSET_TEXTURE = 2,
    DQ_ASSET_AUDIO = 3,
    DQ_ASSET_UI = 4,
    DQ_ASSET_TABLE = 5,
    DQ_ASSET_CODE = 6,
    DQ_ASSET_TYPE_MAX = 7
} dq_asset_type;

typedef enum dq_pack_status {
    DQ_PACK_OK = 0,
    DQ_PACK_ERR_NULL,
    DQ_PACK_ERR_TOO_SMALL,
    DQ_PACK_ERR_MAGIC,
    DQ_PACK_ERR_VERSION,
    DQ_PACK_ERR_COUNT,
    DQ_PACK_ERR_HEADER,
    DQ_PACK_ERR_DATA_OFFSET,
    DQ_PACK_ERR_ENTRY_RANGE,
    DQ_PACK_ERR_ALIGNMENT,
    DQ_PACK_ERR_TYPE,
    DQ_PACK_ERR_SIZE,
    DQ_PACK_ERR_CRC
} dq_pack_status;

typedef struct dq_asset_entry {
    uint32_t name_hash;
    uint32_t offset;
    uint32_t size;
    uint32_t crc32;
    uint16_t type;
    uint16_t align_log2;
} dq_asset_entry;

typedef struct dq_asset_pack {
    uint16_t version;
    uint16_t flags;
    uint32_t entry_count;
    uint32_t header_size;
    uint32_t data_offset;
    uint32_t file_size;
    uint8_t rom_sha1[20];
    char build_id[9];
    const uint8_t *entries; /* raw entry table, entry_count * 24 bytes */
    const uint8_t *file;
} dq_asset_pack;

const char *dq_pack_status_str(dq_pack_status status);

/* Validates the container structure only (not entry CRCs). */
dq_pack_status dq_asset_pack_open(dq_asset_pack *pack, const void *file, size_t size);

/* Reads entry index [0, entry_count) with all fields decoded. */
dq_pack_status dq_asset_pack_entry(const dq_asset_pack *pack, uint32_t index,
                                   dq_asset_entry *out);

dq_pack_status dq_asset_pack_find(const dq_asset_pack *pack, const char *name,
                                  dq_asset_entry *out);

/* Returns a pointer into the mapped file, or NULL on any bounds failure. */
const uint8_t *dq_asset_pack_data(const dq_asset_pack *pack,
                                  const dq_asset_entry *entry);

bool dq_asset_pack_verify_crc(const dq_asset_pack *pack,
                              const dq_asset_entry *entry);

uint32_t dq_asset_name_hash(const char *name);

#endif /* DQIX3DS_ASSETPACK_H */
