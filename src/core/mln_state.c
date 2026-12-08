#include "dqix3ds/mln_state.h"

#include <string.h>

const char *dq_mln_error_name(dq_mln_error error) {
    switch (error) {
    case DQ_MLN_OK:
        return "ok";
    case DQ_MLN_ERR_SHORT:
        return "short";
    case DQ_MLN_ERR_MAGIC:
        return "magic";
    case DQ_MLN_ERR_VERSION:
        return "version";
    case DQ_MLN_ERR_LENGTH:
        return "length";
    case DQ_MLN_ERR_RANGE:
        return "range";
    case DQ_MLN_ERR_MISSING:
        return "missing";
    case DQ_MLN_ERR_SECTION:
        return "section";
    case DQ_MLN_ERR_STATE:
        return "state";
    }
    return "unknown";
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

bool dq_mln_parse(const void *data, size_t size, dq_mln *out,
                  dq_mln_error *error) {
    dq_mln_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_MLN_OK;
    if (data == NULL || out == NULL) {
        *error = DQ_MLN_ERR_STATE;
        return false;
    }
    memset(out, 0, sizeof *out);
    if (size < DQ_MLN_HEADER_SIZE) {
        *error = DQ_MLN_ERR_SHORT;
        return false;
    }
    const uint8_t *bytes = (const uint8_t *)data;
    if (memcmp(bytes, "MELN", 4u) != 0) {
        *error = DQ_MLN_ERR_MAGIC;
        return false;
    }
    const uint16_t major = rd16(bytes + 4);
    const uint16_t minor = rd16(bytes + 6);
    if (major != DQ_MLN_MAJOR || minor > DQ_MLN_MINOR) {
        *error = DQ_MLN_ERR_VERSION;
        return false;
    }
    if ((uint64_t)rd32(bytes + 8) != (uint64_t)size) {
        *error = DQ_MLN_ERR_LENGTH;
        return false;
    }
    out->data = bytes;
    out->size = size;
    out->major = major;
    out->minor = minor;

    /* Sections start at 0x10 (Savestate::FindSection). A section length includes
     * its own 16-byte header, so a zero or too-small length is a corrupt table. */
    uint64_t offset = DQ_MLN_HEADER_SIZE;
    while (offset < (uint64_t)size) {
        if (offset + DQ_MLN_SECTION_HEADER_SIZE > (uint64_t)size) {
            *error = DQ_MLN_ERR_RANGE;
            return false;
        }
        const uint32_t length = rd32(bytes + offset + 4u);
        if (length < DQ_MLN_SECTION_HEADER_SIZE ||
            offset + (uint64_t)length > (uint64_t)size) {
            *error = DQ_MLN_ERR_RANGE;
            return false;
        }
        if (out->section_count >= DQ_MLN_MAX_SECTIONS) {
            *error = DQ_MLN_ERR_RANGE;
            return false;
        }
        dq_mln_section *section = &out->sections[out->section_count];
        memcpy(section->magic, bytes + offset, 4u);
        section->magic[4] = '\0';
        section->offset = (uint32_t)(offset + DQ_MLN_SECTION_HEADER_SIZE);
        section->length = length - DQ_MLN_SECTION_HEADER_SIZE;
        out->section_count += 1u;
        offset += length;
    }
    if (offset != (uint64_t)size) {
        *error = DQ_MLN_ERR_RANGE; /* trailing bytes that are not a section */
        return false;
    }
    return true;
}

int dq_mln_find(const dq_mln *state, const char *magic) {
    if (state == NULL || magic == NULL) {
        return -1;
    }
    for (uint32_t i = 0; i < state->section_count; ++i) {
        if (memcmp(state->sections[i].magic, magic, 4u) == 0) {
            return (int)i;
        }
    }
    return -1;
}

bool dq_mln_arm9_cpu(const dq_mln *state, dq_mln_arm9 *out,
                     dq_mln_error *error) {
    dq_mln_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_MLN_OK;
    if (state == NULL || out == NULL) {
        *error = DQ_MLN_ERR_STATE;
        return false;
    }
    const int index = dq_mln_find(state, "ARM9");
    if (index < 0) {
        *error = DQ_MLN_ERR_MISSING;
        return false;
    }
    const dq_mln_section *section = &state->sections[index];
    /* Cycles, Halted, R[16], CPSR: the last byte read is at +75. */
    if (section->length < 76u) {
        *error = DQ_MLN_ERR_SECTION;
        return false;
    }
    const uint8_t *base = state->data + section->offset;
    out->cycles = rd32(base + 0u);
    out->halted = rd32(base + 4u);
    /* ARM::DoSavestate writes R[16] in order, so r[i] is the u32 at +8+4*i. */
    for (unsigned i = 0; i < 16u; ++i) {
        out->regs[i] = rd32(base + 8u + i * 4u);
    }
    out->cpsr = rd32(base + 8u + 16u * 4u);
    out->pc = out->regs[15];
    /* melonDS 1.1 src/ARM.cpp (ARM::GdbCheckB/C): the executed instruction is
     * R[15] - 2 in Thumb and R[15] - 4 in ARM. */
    out->pc_exec = out->pc - ((out->cpsr & 0x20u) != 0u ? 2u : 4u);
    return true;
}

bool dq_mln_nds_irq(const dq_mln *state, dq_mln_irq *out, dq_mln_error *error) {
    dq_mln_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_MLN_OK;
    if (state == NULL || out == NULL) {
        *error = DQ_MLN_ERR_STATE;
        return false;
    }
    const int index = dq_mln_find(state, "NDSG");
    if (index < 0) {
        *error = DQ_MLN_ERR_MISSING;
        return false;
    }
    const dq_mln_section *section = &state->sections[index];
    /* Offsets inside the section's data, as NDS::DoSavestate writes it. */
    const uint32_t ime_at = 4u + 0x1000000u + 0x8000u + 0x10000u + 4u + 16u + 16u + 2u;
    const uint32_t if2_end = ime_at + 8u + 8u + 8u + 4u + 4u;
    if (section->length < if2_end) {
        *error = DQ_MLN_ERR_SECTION;
        return false;
    }
    const uint8_t *base = state->data + section->offset;
    out->ime = rd32(base + ime_at);
    out->ie = rd32(base + ime_at + 8u);
    out->iflags = rd32(base + ime_at + 16u);
    return true;
}

bool dq_mln_main_ram(const dq_mln *state, const uint8_t **ram,
                     uint32_t *size, dq_mln_error *error) {
    dq_mln_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_MLN_OK;
    if (state == NULL || ram == NULL || size == NULL) {
        *error = DQ_MLN_ERR_STATE;
        return false;
    }
    const int index = dq_mln_find(state, "NDSG");
    if (index < 0) {
        *error = DQ_MLN_ERR_MISSING;
        return false;
    }
    const dq_mln_section *section = &state->sections[index];
    /* u32 config, then MainRAM of DQ_MLN_MAIN_RAM_SIZE bytes. */
    if ((uint64_t)section->length < 4u + DQ_MLN_MAIN_RAM_SIZE) {
        *error = DQ_MLN_ERR_SECTION;
        return false;
    }
    *ram = state->data + section->offset + 4u;
    *size = DQ_MLN_MAIN_RAM_SIZE;
    return true;
}

bool dq_mln_main_ram_digest(const dq_mln *state, uint32_t *digest,
                            dq_mln_error *error) {
    dq_mln_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_MLN_OK;
    if (state == NULL || digest == NULL) {
        *error = DQ_MLN_ERR_STATE;
        return false;
    }
    const int index = dq_mln_find(state, "NDSG");
    if (index < 0) {
        *error = DQ_MLN_ERR_MISSING;
        return false;
    }
    const dq_mln_section *section = &state->sections[index];
    /* u32 config, then MainRAM of DQ_MLN_MAIN_RAM_SIZE bytes. */
    if ((uint64_t)section->length < 4u + DQ_MLN_MAIN_RAM_SIZE) {
        *error = DQ_MLN_ERR_SECTION;
        return false;
    }
    const uint8_t *ram = state->data + section->offset + 4u;
    uint32_t hash = 2166136261u; /* FNV-1a 32-bit offset basis */
    for (uint32_t i = 0; i < DQ_MLN_MAIN_RAM_SIZE; ++i) {
        hash ^= ram[i];
        hash *= 16777619u;
    }
    *digest = hash;
    return true;
}
