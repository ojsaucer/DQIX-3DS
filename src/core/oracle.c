#include "dqix3ds/oracle.h"

#include <string.h>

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

    if (!native->has_ram) {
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
                       "comparable yet";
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
