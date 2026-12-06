#include "dqix3ds/overlay_table.h"

#include <string.h>

static uint32_t read_u32(const uint8_t *bytes, size_t offset) {
    return (uint32_t)bytes[offset]
        | (uint32_t)bytes[offset + 1] << 8
        | (uint32_t)bytes[offset + 2] << 16
        | (uint32_t)bytes[offset + 3] << 24;
}

const char *dq_ovl_result_name(dq_ovl_result result) {
    switch (result) {
    case DQ_OVL_OK: return "ok";
    case DQ_OVL_NULL: return "null";
    case DQ_OVL_SIZE: return "size";
    case DQ_OVL_ID_ORDER: return "id-order";
    case DQ_OVL_RESERVED_FLAGS: return "reserved-flags";
    case DQ_OVL_EMPTY_RAM: return "empty-ram";
    case DQ_OVL_BAD_LOAD: return "bad-load";
    case DQ_OVL_BAD_FILE: return "bad-file";
    case DQ_OVL_STORED_SIZE: return "stored-size";
    case DQ_OVL_BAD_SINIT: return "bad-sinit";
    }
    return "unknown";
}

const char *dq_ovl_encoding_name(dq_ovl_encoding encoding) {
    switch (encoding) {
    case DQ_OVL_ENCODING_RAW: return "raw";
    case DQ_OVL_ENCODING_BLZ: return "blz";
    }
    return "unknown";
}

const char *dq_ovl_protection_name(dq_ovl_protection protection) {
    switch (protection) {
    case DQ_OVL_PROTECTION_NONE: return "none";
    case DQ_OVL_PROTECTION_DS_PROTECT: return "ds-protect";
    }
    return "unknown";
}

const char *dq_ovl_decode_result_name(dq_ovl_decode_result result) {
    switch (result) {
    case DQ_OVL_DECODE_OK: return "ok";
    case DQ_OVL_DECODE_NULL: return "null";
    case DQ_OVL_DECODE_TOO_SMALL: return "too-small";
    case DQ_OVL_DECODE_UNSUPPORTED: return "unsupported";
    }
    return "unknown";
}

static dq_ovl_result validate(dq_ovl_entry *entry, unsigned index) {
    if (entry->id != index) {
        return DQ_OVL_ID_ORDER;
    }
    if ((entry->flags & DQ_OVL_RESERVED_MASK) != 0u) {
        return DQ_OVL_RESERVED_FLAGS;
    }
    if (entry->ram_size == 0u) {
        return DQ_OVL_EMPTY_RAM;
    }
    if ((entry->ram_address & 3u) != 0u
            || entry->ram_address < DQ_OVL_MAIN_RAM_BASE
            || entry->ram_address - DQ_OVL_MAIN_RAM_BASE
                >= DQ_OVL_MAIN_RAM_SIZE
            || entry->ram_size > DQ_OVL_MAIN_RAM_SIZE
                - (entry->ram_address - DQ_OVL_MAIN_RAM_BASE)) {
        return DQ_OVL_BAD_LOAD;
    }
    if (entry->file_id >= DQ_OVL_COUNT) {
        return DQ_OVL_BAD_FILE;
    }

    const uint32_t stored = entry->flags & DQ_OVL_STORED_MASK;
    if ((entry->flags & DQ_OVL_COMPRESSED_BIT) != 0u) {
        /* Compressed: the stored extent is a real but smaller extent. */
        if (stored == 0u || stored >= entry->ram_size) {
            return DQ_OVL_STORED_SIZE;
        }
    } else if (stored != entry->ram_size) {
        return DQ_OVL_STORED_SIZE;
    }

    if (entry->sinit_start == 0u && entry->sinit_end == 0u) {
        return DQ_OVL_OK;
    }
    if (entry->sinit_start == 0u || entry->sinit_end == 0u) {
        return DQ_OVL_BAD_SINIT;
    }
    if ((entry->sinit_start & 3u) != 0u || (entry->sinit_end & 3u) != 0u
            || entry->sinit_start > entry->sinit_end
            || entry->sinit_start < entry->ram_address
            || entry->sinit_end - entry->ram_address > entry->ram_size) {
        return DQ_OVL_BAD_SINIT;
    }
    return DQ_OVL_OK;
}

dq_ovl_result dq_ovl_parse(const uint8_t *bytes, size_t size,
                           dq_ovl_table *out) {
    if (bytes == NULL || out == NULL) {
        return DQ_OVL_NULL;
    }
    memset(out, 0, sizeof *out);
    if (size != DQ_OVL_TABLE_SIZE) {
        return DQ_OVL_SIZE;
    }
    for (unsigned index = 0; index < DQ_OVL_COUNT; index++) {
        const size_t at = (size_t)index * DQ_OVL_ENTRY_SIZE;
        dq_ovl_entry *entry = &out->entries[index];
        entry->id = read_u32(bytes, at + 0);
        entry->ram_address = read_u32(bytes, at + 4);
        entry->ram_size = read_u32(bytes, at + 8);
        entry->bss_size = read_u32(bytes, at + 12);
        entry->sinit_start = read_u32(bytes, at + 16);
        entry->sinit_end = read_u32(bytes, at + 20);
        entry->file_id = read_u32(bytes, at + 24);
        entry->flags = read_u32(bytes, at + 28);
        const dq_ovl_result result = validate(entry, index);
        if (result != DQ_OVL_OK) {
            /* A refused table leaves nothing behind to be read later. */
            memset(out, 0, sizeof *out);
            return result;
        }
    }
    out->count = DQ_OVL_COUNT;
    return DQ_OVL_OK;
}

const dq_ovl_entry *dq_ovl_find(const dq_ovl_table *table,
                                uint32_t overlay_id) {
    if (table == NULL || table->count != DQ_OVL_COUNT) {
        return NULL;
    }
    if (overlay_id >= DQ_OVL_COUNT) {
        return NULL;
    }
    return &table->entries[overlay_id];
}

dq_ovl_encoding dq_ovl_encoding_of(const dq_ovl_entry *entry) {
    if (entry == NULL) {
        return DQ_OVL_ENCODING_RAW;
    }
    return (entry->flags & DQ_OVL_COMPRESSED_BIT) != 0u
        ? DQ_OVL_ENCODING_BLZ : DQ_OVL_ENCODING_RAW;
}

dq_ovl_protection dq_ovl_protection_of(uint32_t overlay_id) {
    /* Only dsd's log records a decryption, and it names overlay 29; a
     * different id is not claimed protected or clear from the table. */
    return overlay_id == DQ_OVL_PROTECTED_ID
        ? DQ_OVL_PROTECTION_DS_PROTECT : DQ_OVL_PROTECTION_NONE;
}

bool dq_ovl_decrypt_supported(void) {
    return false;
}

dq_ovl_decode_result dq_ovl_decode(const dq_ovl_entry *entry,
                                   const uint8_t *src, size_t src_size,
                                   uint8_t *dst, size_t dst_capacity) {
    if (entry == NULL || src == NULL || dst == NULL) {
        return DQ_OVL_DECODE_NULL;
    }
    if (dq_ovl_encoding_of(entry) != DQ_OVL_ENCODING_RAW
            || dq_ovl_protection_of(entry->id)
                == DQ_OVL_PROTECTION_DS_PROTECT) {
        /* BLZ and DS-Protect are both named gaps here, never decoded by
         * guess. */
        return DQ_OVL_DECODE_UNSUPPORTED;
    }
    const size_t stored = (size_t)(entry->flags & DQ_OVL_STORED_MASK);
    if (dst_capacity < stored || src_size < stored) {
        return DQ_OVL_DECODE_TOO_SMALL;
    }
    memcpy(dst, src, stored);
    return DQ_OVL_DECODE_OK;
}
