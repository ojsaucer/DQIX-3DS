/* Compares a native savestate blob (DQSS) with a melonDS state.
 *
 * Usage:
 *   oracle_blob <state.mln> <native-blob>
 *
 * Reads the native blob through dq_oracle_native_from_savestate (magic, version,
 * flags, cpu_bytes, sizes and CRC-32 all checked), takes r[15]/cpsr from the CPU
 * payload, and compares them with the .mln's ARM9 section. The RAM field is
 * reported as not comparable because the native savestate format does not carry
 * guest RAM; the harness's `--oracle-tuple` output carries a digest instead.
 */
#include "dqix3ds/mln_state.h"
#include "dqix3ds/oracle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    const long length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    uint8_t *bytes = (uint8_t *)malloc((size_t)length);
    if (bytes == NULL) {
        fclose(file);
        return NULL;
    }
    const size_t read = fread(bytes, 1u, (size_t)length, file);
    fclose(file);
    if (read != (size_t)length) {
        free(bytes);
        return NULL;
    }
    *size = read;
    return bytes;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s <state.mln> <native-blob>\n", argv[0]);
        return 2;
    }
    size_t state_size = 0;
    uint8_t *state_bytes = read_file(argv[1], &state_size);
    if (state_bytes == NULL) {
        fprintf(stderr, "oracle: cannot read %s\n", argv[1]);
        return 2;
    }
    size_t blob_size = 0;
    uint8_t *blob = read_file(argv[2], &blob_size);
    if (blob == NULL) {
        fprintf(stderr, "oracle: cannot read %s\n", argv[2]);
        free(state_bytes);
        return 2;
    }

    dq_oracle_native native;
    dq_oracle_blob_result blob_result = DQ_ORACLE_BLOB_SHORT;
    if (!dq_oracle_native_from_savestate(blob, blob_size, &native,
                                         &blob_result)) {
        printf("oracle: native blob: %s\n",
               dq_oracle_blob_result_name(blob_result));
        free(blob);
        free(state_bytes);
        return 1;
    }
    dq_mln state;
    dq_mln_error err = DQ_MLN_ERR_SHORT;
    if (!dq_mln_parse(state_bytes, state_size, &state, &err)) {
        printf("oracle: state: %s\n", dq_mln_error_name(err));
        free(blob);
        free(state_bytes);
        return 1;
    }

    dq_oracle_diff diff;
    if (!dq_oracle_compare(&state, &native, &diff, &err)) {
        printf("oracle: compare: %s\n", dq_mln_error_name(err));
        free(blob);
        free(state_bytes);
        return 1;
    }
    printf("native  pc 0x%08X cpsr 0x%08X (from %u-byte blob, crc checked)\n",
           (unsigned)native.pc, (unsigned)native.cpsr, (unsigned)blob_size);
    printf("state   pc 0x%08X cpsr 0x%08X mainram fnv1a 0x%08X\n",
           (unsigned)diff.state_pc, (unsigned)diff.state_cpsr,
           (unsigned)diff.state_digest);
    printf("pc:     %s\n",
           diff.pc == DQ_ORACLE_MATCH ? "match" : "MISMATCH");
    printf("cpsr:   %s\n",
           diff.cpsr == DQ_ORACLE_MATCH ? "match" : "MISMATCH");
    printf("ram:    not comparable (the native savestate carries no RAM)\n");
    printf("meaning: %s\n", diff.meaning);
    free(blob);
    free(state_bytes);
    return 0;
}
