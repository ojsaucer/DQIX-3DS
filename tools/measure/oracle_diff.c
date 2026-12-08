/* Compares a native execution tuple with a melonDS savestate.
 *
 * Usage:
 *   oracle_diff <state.mln> <pc-hex> <cpsr-hex> [digest-hex|none] [ram-bytes]
 *
 * Example (a state compared with itself):
 *   oracle_diff build/tmp/measure-scene.mln 0x020C9BFC 0x1F 0xF9F83E83 16777216
 *
 * The native tuple is supplied by the caller: the native savestate format
 * (dq_savestate) stores the CPU words but not guest RAM, so a native RAM digest
 * has to come from the harness that owns the memory. Passing `none` records
 * that honestly instead of comparing nothing and calling it equal.
 */
#include "dqix3ds/mln_state.h"
#include "dqix3ds/oracle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *field_name(dq_oracle_field field) {
    switch (field) {
    case DQ_ORACLE_MATCH:
        return "match";
    case DQ_ORACLE_MISMATCH:
        return "MISMATCH";
    case DQ_ORACLE_NOT_COMPARABLE:
        return "not comparable";
    }
    return "unknown";
}

static bool parse_hex(const char *text, uint32_t *out) {
    char *end = NULL;
    const unsigned long value = strtoul(text, &end, 16);
    if (end == text || (end != NULL && *end != '\0')) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

int main(int argc, char **argv) {
    if (argc < 4 || argc > 6) {
        fprintf(stderr,
                "usage: %s <state.mln> <pc-hex> <cpsr-hex> "
                "[digest-hex|none] [ram-bytes]\n",
                argv[0]);
        return 2;
    }
    FILE *file = fopen(argv[1], "rb");
    if (file == NULL) {
        fprintf(stderr, "oracle: cannot open %s\n", argv[1]);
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
        printf("oracle: state: %s\n", dq_mln_error_name(err));
        free(bytes);
        return 1;
    }

    dq_oracle_native native;
    memset(&native, 0, sizeof native);
    if (!parse_hex(argv[2], &native.pc) || !parse_hex(argv[3], &native.cpsr)) {
        fprintf(stderr, "oracle: pc and cpsr must be hex numbers\n");
        free(bytes);
        return 2;
    }
    if (argc >= 5 && strcmp(argv[4], "none") != 0) {
        if (!parse_hex(argv[4], &native.ram_digest)) {
            fprintf(stderr, "oracle: digest must be hex or 'none'\n");
            free(bytes);
            return 2;
        }
        native.has_ram = true;
        native.ram_size = DQ_MLN_MAIN_RAM_SIZE;
        if (argc == 6) {
            char *end = NULL;
            const unsigned long size = strtoul(argv[5], &end, 10);
            if (end == argv[5] || (end != NULL && *end != '\0')) {
                fprintf(stderr, "oracle: ram-bytes must be a decimal number\n");
                free(bytes);
                return 2;
            }
            native.ram_size = (uint32_t)size;
        }
    }

    dq_oracle_diff diff;
    if (!dq_oracle_compare(&state, &native, &diff, &err)) {
        printf("oracle: compare: %s\n", dq_mln_error_name(err));
        free(bytes);
        return 1;
    }
    printf("state   pc 0x%08X cpsr 0x%08X mainram fnv1a 0x%08X\n",
           (unsigned)diff.state_pc, (unsigned)diff.state_cpsr,
           (unsigned)diff.state_digest);
    printf("native  pc 0x%08X cpsr 0x%08X mainram %s\n", (unsigned)native.pc,
           (unsigned)native.cpsr,
           native.has_ram ? "digest" : "not supplied");
    printf("pc:     %s\n", field_name(diff.pc));
    printf("cpsr:   %s\n", field_name(diff.cpsr));
    printf("ram:    %s\n", field_name(diff.ram));
    printf("meaning: %s\n", diff.meaning);
    free(bytes);
    return 0;
}
