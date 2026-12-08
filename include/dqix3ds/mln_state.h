/* melonDS 1.1 savestate (`.mln`) reader: header, section table, ARM9 CPU and a
 * MainRAM digest (priority 10, native side of the oracle differential).
 *
 * Every rule here is taken from the pinned melonDS 1.1 source in the ignored
 * `build/tmp/melonds-src` (never linked, never shipped):
 *   - src/Savestate.cpp, "Savestate format": header = "MELN", u16 major, u16
 *     minor, u32 length (must equal the buffer length), u32 reserved; it then
 *     skips to 0x10 and walks sections from there. A section header is 4-byte
 *     magic, u32 length *including* the 16-byte header, then 8 reserved bytes;
 *     `FindSection` returns offset + 16 as the section's first data byte.
 *   - src/Savestate.h: SAVESTATE_MAJOR 13, SAVESTATE_MINOR 0. A different major
 *     is incompatible; a greater minor is "from the future" and is refused.
 *   - src/NDS.cpp, NDS::DoSavestate: section "NDSG", then u32 config, then
 *     MainRAM (MainRAMMaxSize = 0x1000000, src/MemConstants.h).
 *   - src/ARM.cpp, ARM::DoSavestate: section (Num ? "ARM7" : "ARM9"), then u32
 *     Cycles, u32 Halted, u32 R[16], u32 CPSR, ... So R15 (the PC) is the u32 at
 *     section data + 8 + 15*4 = +68, and CPSR follows at +72.
 *
 * Anything the file does not support fails by name; nothing is defaulted.
 * This module reads states only, never writes them, and the states themselves
 * stay in the ignored build tree.
 */
#ifndef DQIX3DS_MLN_STATE_H
#define DQIX3DS_MLN_STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_MLN_HEADER_SIZE 0x10u
#define DQ_MLN_SECTION_HEADER_SIZE 0x10u
#define DQ_MLN_MAX_SECTIONS 64u
#define DQ_MLN_MAJOR 13u
#define DQ_MLN_MINOR 0u
/* MainRAMMaxSize in melonDS 1.1 (src/MemConstants.h). */
#define DQ_MLN_MAIN_RAM_SIZE 0x1000000u

typedef struct dq_mln_section {
    char magic[5]; /* NUL-terminated copy of the 4-byte tag */
    uint32_t offset; /* first data byte (section offset + 16) */
    uint32_t length; /* data bytes (declared length - 16) */
} dq_mln_section;

typedef struct dq_mln {
    const uint8_t *data;
    size_t size;
    uint16_t major;
    uint16_t minor;
    uint32_t section_count;
    dq_mln_section sections[DQ_MLN_MAX_SECTIONS];
} dq_mln;

typedef struct dq_mln_arm9 {
    uint32_t cycles;
    uint32_t halted;
    uint32_t regs[16]; /* R[0]..R[15], from section data + 8 */
    uint32_t cpsr;
    uint32_t pc; /* R[15] as stored: the fetch pointer, the same as regs[15] */
    /* The instruction the core is executing. melonDS keeps R[15] four bytes
     * (ARM) or two bytes (Thumb) past it: src/ARM.cpp, ARM::GdbCheckB and
     * ARM::GdbCheckC both compute `pc_real = R[15] - ((CPSR & 0x20) ? 2 : 4)`.
     * This is that formula and nothing else. */
    uint32_t pc_exec;
} dq_mln_arm9;

typedef enum dq_mln_error {
    DQ_MLN_OK = 0,
    DQ_MLN_ERR_SHORT,     /* buffer too small for the header */
    DQ_MLN_ERR_MAGIC,     /* not "MELN" */
    DQ_MLN_ERR_VERSION,   /* major != 13, or minor > 0 */
    DQ_MLN_ERR_LENGTH,    /* header length does not equal the buffer size */
    DQ_MLN_ERR_RANGE,     /* a section header or body runs past the buffer */
    DQ_MLN_ERR_MISSING,   /* a required section is absent */
    DQ_MLN_ERR_SECTION,   /* a section is too small for the fields asked for */
    DQ_MLN_ERR_STATE      /* NULL argument */
} dq_mln_error;

const char *dq_mln_error_name(dq_mln_error error);

/* Parses the header and the whole section table. */
bool dq_mln_parse(const void *data, size_t size, dq_mln *out,
                  dq_mln_error *error);

/* Index into `sections`, or -1 when absent. `magic` is 4 characters. */
int dq_mln_find(const dq_mln *state, const char *magic);

/* ARM9 CPU registers from the "ARM9" section. */
bool dq_mln_arm9_cpu(const dq_mln *state, dq_mln_arm9 *out,
                     dq_mln_error *error);

/* ARM9 interrupt registers from the "NDSG" section. melonDS 1.1
 * src/NDS.cpp, NDS::DoSavestate writes, inside "NDSG" and in this order:
 *   u32 config, MainRAM (MainRAMMaxSize 0x1000000), SharedWRAM (0x8000),
 *   ARM7WRAM (0x10000), ExMemCnt (2 u16), ROMSeed0/1 (2 x 16 bytes),
 *   WifiWaitCnt (u16), IME[2], IE[2], IF[2], IE2, IF2 (u32 each).
 * Index 0 is ARM9, index 1 is ARM7. Sizes are from src/MemConstants.h. */
typedef struct dq_mln_irq {
    uint32_t ime;
    uint32_t ie;
    uint32_t iflags;
} dq_mln_irq;

bool dq_mln_nds_irq(const dq_mln *state, dq_mln_irq *out, dq_mln_error *error);

/* FNV-1a (32-bit) over the 16 MiB MainRAM block at "NDSG" + 4. */
bool dq_mln_main_ram_digest(const dq_mln *state, uint32_t *digest,
                            dq_mln_error *error);

/* The 16 MiB MainRAM block itself: "NDSG" + 4, the same bytes the digest
 * covers. Borrowed, valid while `state` is. A section shorter than
 * 4 + DQ_MLN_MAIN_RAM_SIZE is refused by name rather than truncated. */
bool dq_mln_main_ram(const dq_mln *state, const uint8_t **ram,
                     uint32_t *size, dq_mln_error *error);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_MLN_STATE_H */
