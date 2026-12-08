#include "dqix3ds/oracle.h"

#include <string.h>

#include "dqix3ds/crc32.h"
#include "dqix3ds/savestate.h"


bool dq_oracle_compare(const dq_mln *state, const dq_oracle_native *native,
                       dq_oracle_diff *out, dq_mln_error *error) {
    dq_mln_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_MLN_OK;
    if (state == NULL || native == NULL || out == NULL) {
        *error = DQ_MLN_ERR_STATE;
        return false;
    }
    memset(out, 0, sizeof *out);

    dq_mln_arm9 cpu;
    if (!dq_mln_arm9_cpu(state, &cpu, error)) {
        return false;
    }
    uint32_t digest = 0;
    if (!dq_mln_main_ram_digest(state, &digest, error)) {
        return false;
    }
    out->state_pc = cpu.pc;
    out->state_cpsr = cpu.cpsr;
    out->state_digest = digest;

    out->pc = (cpu.pc == native->pc) ? DQ_ORACLE_MATCH : DQ_ORACLE_MISMATCH;
    out->cpsr =
        (cpu.cpsr == native->cpsr) ? DQ_ORACLE_MATCH : DQ_ORACLE_MISMATCH;

    if (out->pc == DQ_ORACLE_MISMATCH) {
        /* Two different instructions in two different runs: whatever the RAM
         * digests say, they are not two descriptions of the same moment, so the
         * memory field is left uncompared rather than reported as a mismatch. */
        out->ram = DQ_ORACLE_NOT_COMPARABLE;
    } else if (!native->has_ram) {
        out->ram = DQ_ORACLE_NOT_COMPARABLE;
    } else if (native->ram_size != DQ_MLN_MAIN_RAM_SIZE) {
        /* A digest over other bytes answers a different question. */
        out->ram = DQ_ORACLE_NOT_COMPARABLE;
    } else {
        out->ram = (digest == native->ram_digest) ? DQ_ORACLE_MATCH
                                                  : DQ_ORACLE_MISMATCH;
    }

    if (out->pc == DQ_ORACLE_MISMATCH) {
        out->meaning = "different execution point (pc differs): memory is not "
                       "compared";
    } else if (out->cpsr == DQ_ORACLE_MISMATCH) {
        out->meaning = "same pc, different cpsr (mode or flags): different "
                       "execution state";
    } else if (out->ram == DQ_ORACLE_NOT_COMPARABLE) {
        out->meaning = "same execution point; the native RAM digest is absent or "
                       "covers a different extent, so it is not compared";
    } else if (out->ram == DQ_ORACLE_MISMATCH) {
        out->meaning = "same execution point, different memory contents";
    } else {
        out->meaning = "identical at this point: pc, cpsr and the 16 MiB digest "
                       "agree";
    }
    return true;
}
const char *dq_oracle_blob_result_name(dq_oracle_blob_result result) {
    switch (result) {
    case DQ_ORACLE_BLOB_OK:
        return "ok";
    case DQ_ORACLE_BLOB_SHORT:
        return "short";
    case DQ_ORACLE_BLOB_MAGIC:
        return "magic";
    case DQ_ORACLE_BLOB_VERSION:
        return "version";
    case DQ_ORACLE_BLOB_FLAGS:
        return "flags";
    case DQ_ORACLE_BLOB_CPU_BYTES:
        return "cpu-bytes";
    case DQ_ORACLE_BLOB_SIZE:
        return "size";
    case DQ_ORACLE_BLOB_CRC:
        return "crc";
    }
    return "unknown";
}

static uint32_t blob_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

bool dq_oracle_native_from_savestate(const void *blob, size_t size,
                                     dq_oracle_native *out,
                                     dq_oracle_blob_result *result) {
    dq_oracle_blob_result ignored;
    if (result == NULL) {
        result = &ignored;
    }
    *result = DQ_ORACLE_BLOB_OK;
    if (blob == NULL || out == NULL) {
        *result = DQ_ORACLE_BLOB_SHORT;
        return false;
    }
    const uint8_t *bytes = (const uint8_t *)blob;
    if (size < DQ_SAVESTATE_HEADER_BYTES) {
        *result = DQ_ORACLE_BLOB_SHORT;
        return false;
    }
    if (blob_rd32(bytes) != DQ_SAVESTATE_MAGIC) {
        *result = DQ_ORACLE_BLOB_MAGIC;
        return false;
    }
    if (blob_rd32(bytes + 4u) != DQ_SAVESTATE_VERSION) {
        *result = DQ_ORACLE_BLOB_VERSION;
        return false;
    }
    if (blob_rd32(bytes + 8u) != DQ_SAVESTATE_FLAGS) {
        *result = DQ_ORACLE_BLOB_FLAGS;
        return false;
    }
    const uint32_t cpu_bytes = blob_rd32(bytes + 0x0Cu);
    if (cpu_bytes != DQ_CPU_ABI_BYTES) {
        *result = DQ_ORACLE_BLOB_CPU_BYTES;
        return false;
    }
    const uint32_t depth = blob_rd32(bytes + 0x10u);
    const uint32_t bank_len = blob_rd32(bytes + 0x14u);
    const uint32_t payload = blob_rd32(bytes + 0x18u);
    const uint32_t total = blob_rd32(bytes + 0x1Cu);
    if (bank_len > DQ_SAVESTATE_BANK_ID_MAX ||
        payload != cpu_bytes + depth * 4u + bank_len ||
        total != DQ_SAVESTATE_HEADER_BYTES + payload ||
        size < total) {
        *result = DQ_ORACLE_BLOB_SIZE;
        return false;
    }
    uint32_t crc = dq_crc32(bytes, 0x20u);
    crc = dq_crc32_update(crc, bytes + DQ_SAVESTATE_HEADER_BYTES, payload);
    if (crc != blob_rd32(bytes + 0x20u)) {
        *result = DQ_ORACLE_BLOB_CRC;
        return false;
    }

    const uint8_t *payload_at = bytes + DQ_SAVESTATE_HEADER_BYTES;
    memset(out, 0, sizeof *out);
    out->pc = blob_rd32(payload_at + 15u * 4u);
    out->cpsr = blob_rd32(payload_at + 16u * 4u);
    out->has_ram = false; /* the blob carries no guest RAM */
    out->ram_digest = 0u;
    out->ram_size = 0u;
    return true;
}
