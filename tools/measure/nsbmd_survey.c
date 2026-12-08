/* Surveys an extracted asset tree for NSBMD containers and render command lists.
 *
 * Usage: find <dir> -type f | nsbmd_survey
 *
 * Scans each file for a "BMD0" stamp, parses from there, and reports counts:
 * containers, models, shapes, draw commands, materials, and the refusals by
 * error name. Only numbers are printed; nothing is written and no asset bytes
 * leave the extracted tree.
 */
#include "dqix3ds/nsbmd.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BYTES (32u * 1024u * 1024u)

static unsigned containers;
static unsigned bmd_refused;
static unsigned bmd_short;
static unsigned bmd_range;
static unsigned bmd_dict;
static unsigned bmd_other;
static unsigned models;
static unsigned models_with_materials;
static unsigned models_with_draws;
static unsigned draw_commands;
static unsigned draw_refused_command;
static unsigned draw_refused_range;
static unsigned draw_refused_too_many;
static unsigned meshes_max;
static unsigned materials_max;
static unsigned draws_max;

/* Measurement-only walker: the documented parameter counts plus an override for
 * 0x47, so the one opcode nsbmd_docs marks with a question mark ("1 parameter
 * (2 for 0x47?)") can be tested against real data. This lives in the survey
 * harness, never in the shipped decoder: the decoder keeps refusing 0x47. */
static unsigned survey_params_for(uint8_t opcode, unsigned override_47,
                                  bool *known) {
    *known = true;
    switch (opcode) {
    case 0x00:
    case 0x40:
    case 0x80:
    case 0x01:
    case 0x0B:
    case 0x2B:
        return 0u;
    case 0x02:
    case 0x0C:
    case 0x0D:
        return 2u;
    case 0x03:
    case 0x04:
    case 0x24:
    case 0x44:
    case 0x05:
    case 0x08:
    case 0x07:
        return 1u;
    case 0x06:
        return 3u;
    case 0x26:
    case 0x46:
        return 4u;
    case 0x66:
        return 5u;
    case 0x47:
        return override_47;
    default:
        *known = false;
        return 0u;
    }
}

static bool survey_walk_47(const dq_nsbmd *bmd, const dq_nsbmd_model *model,
                           unsigned override_47) {
    const uint64_t start = (uint64_t)model->offset + model->render_cmds_offset;
    const uint64_t limit = (uint64_t)model->offset + model->size;
    if (model->render_cmds_offset == 0u || limit > bmd->size || start >= limit) {
        return false;
    }
    uint64_t at = start;
    while (at < limit) {
        const uint8_t opcode = bmd->data[at];
        bool known = false;
        unsigned params = 0u;
        if (opcode == 0x09u) {
            if (at + 3u > limit) {
                return false;
            }
            params = 2u + 3u * bmd->data[at + 2u];
        } else {
            params = survey_params_for(opcode, override_47, &known);
            if (!known) {
                return false;
            }
        }
        if (at + 1u + params > limit) {
            return false;
        }
        if (opcode == 0x01u) {
            return true;
        }
        at += 1u + params;
    }
    return false;
}

static void survey_bmd(const uint8_t *bytes, size_t size) {
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    if (!dq_nsbmd_parse(bytes, size, &bmd, &err)) {
        bmd_refused += 1u;
        if (err == DQ_NSBMD_ERR_SHORT) {
            bmd_short += 1u;
        } else if (err == DQ_NSBMD_ERR_RANGE) {
            bmd_range += 1u;
        } else if (err == DQ_NSBMD_ERR_DICT) {
            bmd_dict += 1u;
        } else {
            bmd_other += 1u;
        }
        return;
    }
    containers += 1u;
    models += bmd.model_count;
    for (unsigned i = 0; i < bmd.model_count; ++i) {
        const dq_nsbmd_model *model = &bmd.models[i];
        if (model->material_offset != 0u) {
            models_with_materials += 1u;
        }
        if (model->num_shapes > meshes_max) {
            meshes_max = model->num_shapes;
        }
        if (model->num_materials > materials_max) {
            materials_max = model->num_materials;
        }
        dq_nsbmd_draw draws[DQ_NSBMD_MAX_DRAWS];
        unsigned count = 0u;
        dq_nsbmd_error derr = DQ_NSBMD_ERR_SHORT;
        dq_nsbmd_cmd_diagnostic diag;
        diag.opcode = 0u;
        diag.offset = 0u;
        if (!dq_nsbmd_draw_commands(&bmd, model, draws, DQ_NSBMD_MAX_DRAWS,
                                    &count, &diag, &derr)) {
            if (derr == DQ_NSBMD_ERR_COMMAND) {
                draw_refused_command += 1u;
                printf("  refused opcode 0x%02X at model+0x%llX (0x47 with "
                       "1 parameter reaches End: %s, with 2: %s)\n",
                       (unsigned)diag.opcode,
                       (unsigned long long)diag.offset,
                       survey_walk_47(&bmd, model, 1u) ? "yes" : "no",
                       survey_walk_47(&bmd, model, 2u) ? "yes" : "no");
            } else if (derr == DQ_NSBMD_ERR_RANGE) {
                draw_refused_range += 1u;
            } else if (derr == DQ_NSBMD_ERR_TOO_MANY) {
                draw_refused_too_many += 1u;
            }
            continue;
        }
        if (count != 0u) {
            models_with_draws += 1u;
        }
        draw_commands += count;
        if (count > draws_max) {
            draws_max = count;
        }
    }
}

static void survey_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return;
    }
    uint8_t *bytes = (uint8_t *)malloc(MAX_BYTES);
    if (bytes == NULL) {
        fclose(file);
        return;
    }
    const size_t read = fread(bytes, 1u, MAX_BYTES, file);
    fclose(file);
    for (size_t at = 0; at + 4u <= read; ++at) {
        if (memcmp(bytes + at, "BMD0", 4u) != 0) {
            continue;
        }
        survey_bmd(bytes + at, read - at);
    }
    free(bytes);
}

int main(void) {
    char line[4096];
    while (fgets(line, sizeof line, stdin) != NULL) {
        size_t len = strlen(line);
        while (len > 0u && (line[len - 1u] == '\n' || line[len - 1u] == '\r')) {
            line[--len] = '\0';
        }
        if (len > 0u) {
            survey_file(line);
        }
    }
    printf("BMD0 containers parsed: %u, refused: %u (short %u, range %u, dict "
           "%u, other %u)\n",
           containers, bmd_refused, bmd_short, bmd_range, bmd_dict, bmd_other);
    printf("models: %u, with a material list: %u, with draw commands: %u\n",
           models, models_with_materials, models_with_draws);
    printf("draw commands: %u (max per model %u)\n", draw_commands, draws_max);
    printf("largest model: %u meshes, %u materials\n", meshes_max,
           materials_max);
    printf("draw list refused: command %u, range %u, too-many %u\n",
           draw_refused_command, draw_refused_range, draw_refused_too_many);
    return 0;
}
