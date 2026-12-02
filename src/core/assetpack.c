#include "dqix3ds/assetpack.h"

#include "dqix3ds/crc32.h"

#include <string.h>

static uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

const char *dq_pack_status_str(dq_pack_status status) {
    switch (status) {
    case DQ_PACK_OK: return "ok";
    case DQ_PACK_ERR_NULL: return "null argument";
    case DQ_PACK_ERR_TOO_SMALL: return "file smaller than package header";
    case DQ_PACK_ERR_MAGIC: return "bad magic";
    case DQ_PACK_ERR_VERSION: return "unsupported version";
    case DQ_PACK_ERR_COUNT: return "entry count out of range";
    case DQ_PACK_ERR_HEADER: return "header size inconsistent with entry count";
    case DQ_PACK_ERR_DATA_OFFSET: return "data offset invalid";
    case DQ_PACK_ERR_ENTRY_RANGE: return "entry outside file bounds";
    case DQ_PACK_ERR_ALIGNMENT: return "entry alignment invalid";
    case DQ_PACK_ERR_TYPE: return "unknown asset type";
    case DQ_PACK_ERR_SIZE: return "file exceeds 4 GiB container limit";
    case DQ_PACK_ERR_CRC: return "crc mismatch";
    default: return "unknown status";
    }
}

dq_pack_status dq_asset_pack_open(dq_asset_pack *pack, const void *file, size_t size) {
    if (!pack || !file) {
        return DQ_PACK_ERR_NULL;
    }
    memset(pack, 0, sizeof *pack);

    if (size < DQ_PACK_HEADER_SIZE) {
        return DQ_PACK_ERR_TOO_SMALL;
    }
    if (size > UINT32_MAX) {
        return DQ_PACK_ERR_SIZE;
    }
    const uint8_t *bytes = (const uint8_t *)file;
    if (rd_u32(bytes) != DQ_PACK_MAGIC) {
        return DQ_PACK_ERR_MAGIC;
    }
    if (rd_u16(bytes + 4) != DQ_PACK_VERSION) {
        return DQ_PACK_ERR_VERSION;
    }

    const uint32_t count = rd_u32(bytes + 8);
    const uint32_t header_size = rd_u32(bytes + 12);
    const uint32_t data_offset = rd_u32(bytes + 16);

    if (count > DQ_PACK_MAX_ENTRIES) {
        return DQ_PACK_ERR_COUNT;
    }
    const uint64_t expected_header =
        (uint64_t)DQ_PACK_HEADER_SIZE + (uint64_t)count * DQ_PACK_ENTRY_SIZE;
    if (header_size != expected_header || header_size > size) {
        return DQ_PACK_ERR_HEADER;
    }
    if ((data_offset & 15u) != 0 || data_offset < header_size || data_offset > size) {
        return DQ_PACK_ERR_DATA_OFFSET;
    }

    pack->version = DQ_PACK_VERSION;
    pack->flags = rd_u16(bytes + 6);
    pack->entry_count = count;
    pack->header_size = header_size;
    pack->data_offset = data_offset;
    pack->file_size = (uint32_t)size;
    memcpy(pack->rom_sha1, bytes + 0x14, sizeof pack->rom_sha1);
    memcpy(pack->build_id, bytes + 0x28, 8);
    pack->build_id[8] = '\0';
    pack->entries = bytes + DQ_PACK_HEADER_SIZE;
    pack->file = bytes;
    return DQ_PACK_OK;
}

dq_pack_status dq_asset_pack_entry(const dq_asset_pack *pack, uint32_t index,
                                   dq_asset_entry *out) {
    if (!pack || !out) {
        return DQ_PACK_ERR_NULL;
    }
    if (index >= pack->entry_count) {
        return DQ_PACK_ERR_COUNT;
    }
    const uint8_t *p = pack->entries + (size_t)index * DQ_PACK_ENTRY_SIZE;
    out->name_hash = rd_u32(p);
    out->offset = rd_u32(p + 4);
    out->size = rd_u32(p + 8);
    out->crc32 = rd_u32(p + 12);
    out->type = rd_u16(p + 16);
    out->align_log2 = rd_u16(p + 18);

    if (out->type >= DQ_ASSET_TYPE_MAX) {
        return DQ_PACK_ERR_TYPE;
    }
    if (out->align_log2 > 12) {
        return DQ_PACK_ERR_ALIGNMENT;
    }
    if (out->offset < pack->data_offset ||
        (uint64_t)out->offset + out->size > pack->file_size) {
        return DQ_PACK_ERR_ENTRY_RANGE;
    }
    const uint32_t alignment = 1u << out->align_log2;
    if ((out->offset & (alignment - 1u)) != 0) {
        return DQ_PACK_ERR_ALIGNMENT;
    }
    return DQ_PACK_OK;
}

dq_pack_status dq_asset_pack_find(const dq_asset_pack *pack, const char *name,
                                  dq_asset_entry *out) {
    if (!pack || !name || !out) {
        return DQ_PACK_ERR_NULL;
    }
    const uint32_t hash = dq_asset_name_hash(name);
    for (uint32_t i = 0; i < pack->entry_count; i++) {
        dq_asset_entry entry;
        const dq_pack_status status = dq_asset_pack_entry(pack, i, &entry);
        if (status != DQ_PACK_OK) {
            return status;
        }
        if (entry.name_hash == hash) {
            *out = entry;
            return DQ_PACK_OK;
        }
    }
    return DQ_PACK_ERR_ENTRY_RANGE;
}

const uint8_t *dq_asset_pack_data(const dq_asset_pack *pack,
                                  const dq_asset_entry *entry) {
    if (!pack || !entry || !pack->file) {
        return NULL;
    }
    if (entry->offset < pack->data_offset ||
        (uint64_t)entry->offset + entry->size > pack->file_size) {
        return NULL;
    }
    return pack->file + entry->offset;
}

bool dq_asset_pack_verify_crc(const dq_asset_pack *pack,
                              const dq_asset_entry *entry) {
    const uint8_t *data = dq_asset_pack_data(pack, entry);
    if (!data) {
        return false;
    }
    return dq_crc32(data, entry->size) == entry->crc32;
}

uint32_t dq_asset_name_hash(const char *name) {
    return dq_fnv1a_str(name);
}
