/* Nintendo DS ROM header parsing: identity is established before anything else.
 *
 * Only the first 0x200 bytes are needed. The parser is deliberately strict:
 * a dump whose header does not describe a plausible cartridge is rejected so
 * the extractor never produces a package from the wrong file.
 */
#ifndef DQIX3DS_ROMINFO_H
#define DQIX3DS_ROMINFO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct dq_rom_info {
    char title[13];
    char game_code[5];
    char maker_code[3];
    uint8_t unit_code;
    uint8_t encryption_seed;
    uint8_t device_capacity;
    uint32_t arm9_rom_offset;
    uint32_t arm9_entry;
    uint32_t arm9_ram_addr;
    uint32_t arm9_size;
    uint32_t arm7_rom_offset;
    uint32_t arm7_entry;
    uint32_t arm7_ram_addr;
    uint32_t arm7_size;
    uint32_t fnt_offset;
    uint32_t fnt_size;
    uint32_t fat_offset;
    uint32_t fat_size;
    uint32_t overlay9_offset;
    uint32_t overlay9_size;
    uint32_t total_used;
    uint32_t header_size;
} dq_rom_info;

typedef enum dq_rom_status {
    DQ_ROM_OK = 0,
    DQ_ROM_ERR_NULL,
    DQ_ROM_ERR_TOO_SMALL,
    DQ_ROM_ERR_HEADER_SIZE,
    DQ_ROM_ERR_TOTAL_USED,
    DQ_ROM_ERR_ARM9_RANGE,
    DQ_ROM_ERR_ARM7_RANGE,
    DQ_ROM_ERR_GAME_CODE
} dq_rom_status;

const char *dq_rom_status_str(dq_rom_status status);

/* Parses a ROM image already loaded in memory. For a cartridge image, pass the
 * full file size; the header's total_used must not exceed it. */
dq_rom_status dq_rom_parse(const void *rom, size_t size, dq_rom_info *out);

/* Region label from the game code (YDQE/USA, YDQP/Europe, YDQJ/Japan), or
 * "unknown". Never guessed from the filename. */
const char *dq_rom_region(const dq_rom_info *info);

/* True for the three Dragon Quest IX game codes this project targets. */
bool dq_rom_is_dqix(const dq_rom_info *info);

#endif /* DQIX3DS_ROMINFO_H */
