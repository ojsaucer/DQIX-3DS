#include "dqix3ds/rominfo.h"

#include <string.h>

static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

const char *dq_rom_status_str(dq_rom_status status) {
    switch (status) {
    case DQ_ROM_OK: return "ok";
    case DQ_ROM_ERR_NULL: return "null argument";
    case DQ_ROM_ERR_TOO_SMALL: return "file too small for a DS header";
    case DQ_ROM_ERR_HEADER_SIZE: return "implausible header size";
    case DQ_ROM_ERR_TOTAL_USED: return "header total_used exceeds file size";
    case DQ_ROM_ERR_ARM9_RANGE: return "ARM9 image outside file";
    case DQ_ROM_ERR_ARM7_RANGE: return "ARM7 image outside file";
    case DQ_ROM_ERR_GAME_CODE: return "game code is not printable ASCII";
    default: return "unknown status";
    }
}

static void copy_trimmed(char *dst, size_t dst_size, const uint8_t *src, size_t len) {
    size_t n = 0;
    while (n < len && n + 1 < dst_size) {
        const uint8_t c = src[n];
        if (c == 0) {
            break;
        }
        dst[n] = (char)c;
        n++;
    }
    while (n > 0 && (dst[n - 1] == ' ' || dst[n - 1] == '\0')) {
        n--;
    }
    dst[n] = '\0';
}

dq_rom_status dq_rom_parse(const void *rom, size_t size, dq_rom_info *out) {
    if (!rom || !out) {
        return DQ_ROM_ERR_NULL;
    }
    memset(out, 0, sizeof *out);
    if (size < 0x200) {
        return DQ_ROM_ERR_TOO_SMALL;
    }

    const uint8_t *p = (const uint8_t *)rom;
    copy_trimmed(out->title, sizeof out->title, p, 12);
    for (unsigned i = 0; i < 4; i++) {
        const uint8_t c = p[0x0C + i];
        if (c < 0x20 || c > 0x7E) {
            return DQ_ROM_ERR_GAME_CODE;
        }
        out->game_code[i] = (char)c;
    }
    out->game_code[4] = '\0';
    copy_trimmed(out->maker_code, sizeof out->maker_code, p + 0x10, 2);
    out->unit_code = p[0x12];
    out->encryption_seed = p[0x13];
    out->device_capacity = p[0x14];

    out->arm9_rom_offset = rd_u32(p + 0x20);
    out->arm9_entry = rd_u32(p + 0x24);
    out->arm9_ram_addr = rd_u32(p + 0x28);
    out->arm9_size = rd_u32(p + 0x2C);
    out->arm7_rom_offset = rd_u32(p + 0x30);
    out->arm7_entry = rd_u32(p + 0x34);
    out->arm7_ram_addr = rd_u32(p + 0x38);
    out->arm7_size = rd_u32(p + 0x3C);
    out->fnt_offset = rd_u32(p + 0x40);
    out->fnt_size = rd_u32(p + 0x44);
    out->fat_offset = rd_u32(p + 0x48);
    out->fat_size = rd_u32(p + 0x4C);
    out->overlay9_offset = rd_u32(p + 0x50);
    out->overlay9_size = rd_u32(p + 0x54);
    out->total_used = rd_u32(p + 0x6C);
    out->header_size = rd_u32(p + 0x70);

    if (out->header_size < 0x200 || out->header_size > size) {
        return DQ_ROM_ERR_HEADER_SIZE;
    }
    if (out->total_used == 0 || out->total_used > size) {
        return DQ_ROM_ERR_TOTAL_USED;
    }
    if ((uint64_t)out->arm9_rom_offset + out->arm9_size > size) {
        return DQ_ROM_ERR_ARM9_RANGE;
    }
    if ((uint64_t)out->arm7_rom_offset + out->arm7_size > size) {
        return DQ_ROM_ERR_ARM7_RANGE;
    }
    return DQ_ROM_OK;
}

const char *dq_rom_region(const dq_rom_info *info) {
    if (!info) {
        return "unknown";
    }
    if (strcmp(info->game_code, "YDQE") == 0) {
        return "USA";
    }
    if (strcmp(info->game_code, "YDQP") == 0) {
        return "Europe";
    }
    if (strcmp(info->game_code, "YDQJ") == 0) {
        return "Japan";
    }
    return "unknown";
}

bool dq_rom_is_dqix(const dq_rom_info *info) {
    if (!info) {
        return false;
    }
    return strcmp(info->game_code, "YDQE") == 0 ||
           strcmp(info->game_code, "YDQP") == 0 ||
           strcmp(info->game_code, "YDQJ") == 0;
}
