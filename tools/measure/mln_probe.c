/* Prints what a melonDS 1.1 `.mln` state contains, for the oracle differential.
 *
 * Usage: mln_probe <file.mln>
 *
 * Reads the state only. Nothing is written, and the state's bytes are never
 * copied into the repository: only the derived numbers below are printed.
 */
#include "dqix3ds/mln_state.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <file.mln>\n", argv[0]);
        return 2;
    }
    FILE *file = fopen(argv[1], "rb");
    if (file == NULL) {
        fprintf(stderr, "mln: cannot open %s\n", argv[1]);
        return 2;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return 2;
    }
    const long length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return 2;
    }
    uint8_t *bytes = (uint8_t *)malloc((size_t)length);
    if (bytes == NULL) {
        fclose(file);
        return 2;
    }
    const size_t read = fread(bytes, 1u, (size_t)length, file);
    fclose(file);
    if (read != (size_t)length) {
        free(bytes);
        return 2;
    }

    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    if (!dq_mln_parse(bytes, read, &state, &err)) {
        printf("mln: %s\n", dq_mln_error_name(err));
        free(bytes);
        return 1;
    }
    printf("mln: version %u.%u, %zu bytes, %u sections\n", (unsigned)state.major,
           (unsigned)state.minor, read, state.section_count);
    for (uint32_t i = 0; i < state.section_count; ++i) {
        printf("  section %-4s offset 0x%08X data %u bytes\n",
               state.sections[i].magic, (unsigned)state.sections[i].offset,
               (unsigned)state.sections[i].length);
    }

    dq_mln_arm9 cpu;
    if (dq_mln_arm9_cpu(&state, &cpu, &err)) {
        printf("arm9: pc 0x%08X cpsr 0x%08X cycles %u halted %u\n",
               (unsigned)cpu.pc, (unsigned)cpu.cpsr, (unsigned)cpu.cycles,
               (unsigned)cpu.halted);
        /* R[15] is melonDS's fetch pointer; the executed instruction is
         * R[15] - 2 (Thumb) or R[15] - 4 (ARM), src/ARM.cpp. */
        printf("  exec: 0x%08X lr: 0x%08X (fetch pointer 0x%08X)\n",
               (unsigned)cpu.pc_exec, (unsigned)cpu.regs[14],
               (unsigned)cpu.pc);
        for (unsigned r = 0; r < 16u; r += 4u) {
            printf("  r%u..r%u: 0x%08X 0x%08X 0x%08X 0x%08X\n", r, r + 3u,
                   (unsigned)cpu.regs[r], (unsigned)cpu.regs[r + 1u],
                   (unsigned)cpu.regs[r + 2u], (unsigned)cpu.regs[r + 3u]);
        }
    } else {
        printf("arm9: %s\n", dq_mln_error_name(err));
    }

    dq_mln_irq irq;
    if (dq_mln_nds_irq(&state, &irq, &err)) {
        printf("arm9 irq: ime 0x%08X ie 0x%08X if 0x%08X (IME/IE/IF index 0, "
               "NDS::DoSavestate order)\n",
               (unsigned)irq.ime, (unsigned)irq.ie, (unsigned)irq.iflags);
    } else {
        printf("arm9 irq: %s\n", dq_mln_error_name(err));
    }

    uint32_t digest = 0;
    if (dq_mln_main_ram_digest(&state, &digest, &err)) {
        printf("mainram: %u bytes fnv1a32 0x%08X\n",
               (unsigned)DQ_MLN_MAIN_RAM_SIZE, (unsigned)digest);
    } else {
        printf("mainram: %s\n", dq_mln_error_name(err));
    }

    free(bytes);
    return 0;
}
