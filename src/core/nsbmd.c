/* NSBMD (BMD0/MDL0) reading — see include/dqix3ds/nsbmd.h for the layout and
 * its provenance. Every offset is bounds-checked against the caller's buffer;
 * a malformed file is named, never read past. */
#include "dqix3ds/nsbmd.h"

#include <string.h>

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int16_t rds16(const uint8_t *p) {
    return (int16_t)rd16(p);
}

/* True when [offset, offset+length) lies inside a buffer of `size` bytes,
 * computed without overflowing. */
static bool in_range(uint64_t offset, uint64_t length, uint64_t size) {
    return offset <= size && length <= size - offset;
}

const char *dq_nsbmd_error_name(dq_nsbmd_error error) {
    switch (error) {
    case DQ_NSBMD_OK:
        return "ok";
    case DQ_NSBMD_ERR_SHORT:
        return "short";
    case DQ_NSBMD_ERR_STAMP:
        return "stamp";
    case DQ_NSBMD_ERR_BOM:
        return "bom";
    case DQ_NSBMD_ERR_RANGE:
        return "range";
    case DQ_NSBMD_ERR_DICT:
        return "dict";
    case DQ_NSBMD_ERR_TOO_MANY:
        return "too-many";
    case DQ_NSBMD_ERR_SHAPE_DICT:
        return "shape-dict";
    case DQ_NSBMD_ERR_MATERIALS:
        return "materials";
    case DQ_NSBMD_ERR_COMMAND:
        return "command";
    }
    return "unknown";
}

/* One dictionary, as GBATEK describes it. `at` is absolute in `data`. The
 * data-entry size is read from the file, so 4-byte offsets and 8-byte material
 * records are both handled; this reader only interprets 4-byte entries. */
typedef struct dict_view {
    unsigned count;
    uint32_t data_at; /* absolute offset of the first data entry */
    uint16_t entry_size;
    uint32_t names_at; /* absolute offset of the first name */
} dict_view;

static bool dict_read(const uint8_t *data, uint64_t size, uint64_t at,
                      dict_view *out, dq_nsbmd_error *error) {
    if (!in_range(at, 8u, size)) {
        *error = DQ_NSBMD_ERR_RANGE;
        return false;
    }
    const uint8_t *d = data + at;
    const unsigned count = d[1];
    const uint16_t data_section = rd16(d + 6);
    if (count == 0u) {
        /* An empty dictionary is legitimate for the shape list of a model with
         * no shapes; there is nothing to read. */
        out->count = 0u;
        out->data_at = 0u;
        out->entry_size = 0u;
        out->names_at = 0u;
        return true;
    }
    if (!in_range(at + data_section, 4u, size)) {
        *error = DQ_NSBMD_ERR_DICT;
        return false;
    }
    const uint16_t entry_size = rd16(data + at + data_section);
    const uint16_t info_size = rd16(data + at + data_section + 2u);
    if (entry_size == 0u || info_size < 4u + (uint32_t)count * entry_size) {
        *error = DQ_NSBMD_ERR_DICT;
        return false;
    }
    if (!in_range(at + data_section, info_size, size)) {
        *error = DQ_NSBMD_ERR_DICT;
        return false;
    }
    if (!in_range(at + data_section + info_size,
                  (uint64_t)count * DQ_NSBMD_NAME_SIZE, size)) {
        *error = DQ_NSBMD_ERR_DICT;
        return false;
    }
    out->count = count;
    out->data_at = (uint32_t)(at + data_section); /* first entry read below */
    out->entry_size = entry_size;
    out->names_at = (uint32_t)(at + data_section + info_size);
    return true;
}

/* Copies one name out of the dictionary's name table, NUL padded in the file. */
static void dict_name(const uint8_t *data, const dict_view *dict, unsigned index,
                      char *out) {
    const uint8_t *name = data + dict->names_at + index * DQ_NSBMD_NAME_SIZE;
    unsigned i = 0;
    for (; i < DQ_NSBMD_NAME_SIZE; ++i) {
        out[i] = (name[i] == 0u) ? '\0' : (char)name[i];
        if (name[i] == 0u) {
            break;
        }
    }
    for (; i <= DQ_NSBMD_NAME_SIZE; ++i) {
        out[i] = '\0';
    }
}

/* The data entries start after the section's 4-byte header. */
static uint32_t dict_entry_at(const dict_view *dict, unsigned index) {
    return dict->data_at + 4u + (uint32_t)index * dict->entry_size;
}

static bool parse_model(const uint8_t *data, uint64_t size, uint64_t model_at,
                        dq_nsbmd_model *out, dq_nsbmd_error *error) {
    if (!in_range(model_at, 0x40u, size)) {
        *error = DQ_NSBMD_ERR_RANGE;
        return false;
    }
    const uint8_t *m = data + model_at;
    out->offset = (uint32_t)model_at;
    out->size = rd32(m + 0x00);
    out->render_cmds_offset = rd32(m + 0x04);
    out->material_offset = rd32(m + 0x08);
    out->shape_dict_offset = rd32(m + 0x0C);
    out->inverse_bind_offset = rd32(m + 0x10);
    out->num_nodes = m[0x17];
    out->num_materials = m[0x18];
    out->num_shapes = m[0x19];
    out->model_scale = rd32(m + 0x1C);
    out->num_vertices = rd16(m + 0x24);
    out->num_polygons = rd16(m + 0x26);
    out->num_triangles = rd16(m + 0x28);
    out->num_quads = rd16(m + 0x2A);
    for (unsigned i = 0; i < 6u; ++i) {
        out->bounds[i] = rds16(m + 0x2C + i * 2u);
    }
    if (out->size < 0x40u || !in_range(model_at, out->size, size)) {
        *error = DQ_NSBMD_ERR_RANGE;
        return false;
    }

    /* The shape dictionary's data entries are u32 display-list offsets relative
     * to the model, paired with the shape names. */
    if (out->shape_dict_offset != 0u) {
        dict_view dict;
        if (!dict_read(data, size, model_at + out->shape_dict_offset, &dict,
                       error)) {
            return false;
        }
        const unsigned shapes =
            dict.count < DQ_NSBMD_MAX_SHAPES ? dict.count : DQ_NSBMD_MAX_SHAPES;
        if (dict.count > DQ_NSBMD_MAX_SHAPES) {
            *error = DQ_NSBMD_ERR_TOO_MANY;
            return false;
        }
        if (shapes != 0u && dict.entry_size < 4u) {
            *error = DQ_NSBMD_ERR_SHAPE_DICT;
            return false;
        }
        for (unsigned i = 0; i < shapes; ++i) {
            const uint32_t at = dict_entry_at(&dict, i);
            if (!in_range(at, 4u, size)) {
                *error = DQ_NSBMD_ERR_DICT;
                return false;
            }
            /* The dictionary's data entries are relative to the dictionary,
             * not to the model: on `data/enemy/z077a_e2.chr` the six shapes
             * land at model+0x7B4+entry, and their headers' display lists then
             * decode to the model's own 709 vertices and 403 triangles
             * (CTR-255). Added here so `model->offset + shape->offset` is the
             * shape record for every caller. */
            out->shapes[i].offset = out->shape_dict_offset + rd32(data + at);
            dict_name(data, &dict, i, out->shapes[i].name);
        }
        out->shape_count = shapes;
    }
    return true;
}

bool dq_nsbmd_parse(const uint8_t *data, size_t size, dq_nsbmd *out,
                    dq_nsbmd_error *error) {
    dq_nsbmd_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_NSBMD_OK;
    if (out == NULL) {
        *error = DQ_NSBMD_ERR_SHORT;
        return false;
    }
    memset(out, 0, sizeof *out);
    if (data == NULL || size < 0x14u) {
        *error = DQ_NSBMD_ERR_SHORT;
        return false;
    }
    if (memcmp(data, "BMD0", 4u) != 0) {
        *error = DQ_NSBMD_ERR_STAMP;
        return false;
    }
    if (rd16(data + 4u) != 0xFEFFu) {
        *error = DQ_NSBMD_ERR_BOM;
        return false;
    }
    out->data = data;
    out->size = size;
    out->version = rd16(data + 6u);
    out->file_size = rd32(data + 8u);
    const unsigned chunks = rd16(data + 0x0Eu);
    out->mdl0_offset = rd32(data + 0x10u);
    if (chunks >= 2u) {
        if (!in_range(0x14u, 4u, size)) {
            *error = DQ_NSBMD_ERR_SHORT;
            return false;
        }
        out->has_tex0 = true;
        out->tex0_offset = rd32(data + 0x14u);
    }

    if (!in_range(out->mdl0_offset, 8u, size)) {
        *error = DQ_NSBMD_ERR_RANGE;
        return false;
    }
    if (memcmp(data + out->mdl0_offset, "MDL0", 4u) != 0) {
        *error = DQ_NSBMD_ERR_STAMP;
        return false;
    }
    out->mdl0_size = rd32(data + out->mdl0_offset + 4u);
    if (!in_range(out->mdl0_offset, out->mdl0_size, size)) {
        *error = DQ_NSBMD_ERR_RANGE;
        return false;
    }

    dict_view models;
    if (!dict_read(data, size, (uint64_t)out->mdl0_offset + 8u, &models,
                   error)) {
        return false;
    }
    if (models.count > DQ_NSBMD_MAX_MODELS) {
        *error = DQ_NSBMD_ERR_TOO_MANY;
        return false;
    }
    if (models.count != 0u && models.entry_size < 4u) {
        *error = DQ_NSBMD_ERR_DICT;
        return false;
    }
    for (unsigned i = 0; i < models.count; ++i) {
        const uint32_t at = dict_entry_at(&models, i);
        if (!in_range(at, 4u, size)) {
            *error = DQ_NSBMD_ERR_DICT;
            return false;
        }
        const uint32_t model_offset = rd32(data + at);
        if (!parse_model(data, size, (uint64_t)out->mdl0_offset + model_offset,
                         &out->models[i], error)) {
            memset(&out->models[i], 0, sizeof out->models[i]);
            return false;
        }
        out->model_count = i + 1u;
    }
    return true;
}
int dq_nsbmd_pairing_for_material(const dq_nsbmd_pairing *pairings,
                                  unsigned count, unsigned material) {
    if (pairings == NULL || material >= 32u) {
        return -1;
    }
    for (unsigned i = 0; i < count; ++i) {
        if ((pairings[i].materials & (1u << material)) != 0u) {
            return (int)i;
        }
    }
    return -1;
}

bool dq_nsbmd_material_pairings(const dq_nsbmd *bmd,
                                const dq_nsbmd_model *model, bool palettes,
                                dq_nsbmd_pairing *out, unsigned max,
                                unsigned *count, dq_nsbmd_error *error) {
    dq_nsbmd_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_NSBMD_OK;
    if (bmd == NULL || model == NULL || out == NULL || count == NULL) {
        *error = DQ_NSBMD_ERR_SHORT;
        return false;
    }
    *count = 0u;
    if (model->material_offset == 0u) {
        return true;
    }
    const uint64_t list_at = (uint64_t)model->offset + model->material_offset;
    if (!in_range(list_at, 4u, bmd->size)) {
        *error = DQ_NSBMD_ERR_MATERIALS;
        return false;
    }
    const uint16_t pairing_off =
        rd16(bmd->data + list_at + (palettes ? 2u : 0u));
    if (pairing_off == 0u) {
        return true;
    }
    const uint64_t pairings_at = list_at + pairing_off;
    dict_view dict;
    if (!dict_read(bmd->data, bmd->size, pairings_at, &dict, error)) {
        *error = DQ_NSBMD_ERR_MATERIALS;
        return false;
    }
    if (dict.count > max) {
        *error = DQ_NSBMD_ERR_TOO_MANY;
        return false;
    }
    if (dict.count != 0u && dict.entry_size < 4u) {
        *error = DQ_NSBMD_ERR_MATERIALS;
        return false;
    }
    for (unsigned i = 0; i < dict.count; ++i) {
        const uint32_t at = dict_entry_at(&dict, i);
        if (!in_range(at, 4u, bmd->size)) {
            *error = DQ_NSBMD_ERR_MATERIALS;
            return false;
        }
        /* MaterialIdxList: offset relative to its own record, u8 count. */
        const uint16_t indices_off = rd16(bmd->data + at);
        const unsigned indices = bmd->data[at + 2u];
        const uint64_t indices_at = (uint64_t)at + indices_off;
        if (!in_range(indices_at, indices, bmd->size)) {
            *error = DQ_NSBMD_ERR_MATERIALS;
            return false;
        }
        dq_nsbmd_pairing *pairing = &out[i];
        memset(pairing, 0, sizeof *pairing);
        dict_name(bmd->data, &dict, i, pairing->name);
        for (unsigned j = 0; j < indices; ++j) {
            const unsigned material = bmd->data[indices_at + j];
            if (material < 32u) {
                pairing->materials |= 1u << material;
            } else {
                pairing->over_32 += 1u;
            }
        }
    }
    *count = dict.count;
    return true;
}
/* Parameter count for a documented render command opcode. Returns false for an
 * opcode whose parameter layout the document does not state definitely. */
static bool command_params(uint8_t opcode, unsigned *params) {
    switch (opcode) {
    case 0x00:
    case 0x40:
    case 0x80: /* Nop */
    case 0x01: /* End */
    case 0x0B:
    case 0x2B:
        *params = 0u;
        return true;
    case 0x02:
    case 0x0C:
    case 0x0D:
        *params = 2u;
        return true;
    case 0x03:
    case 0x04:
    case 0x24:
    case 0x44:
    case 0x05:
    case 0x08:
        *params = 1u;
        return true;
    case 0x06:
        *params = 3u;
        return true;
    case 0x26:
    case 0x46:
        *params = 4u;
        return true;
    case 0x66:
        *params = 5u;
        return true;
    case 0x07:
        *params = 1u;
        return true;
    default:
        /* 0x09 (variable) is handled by the caller; 0x47 and anything else has
         * no definite parameter count in the document, so it is refused. */
        return false;
    }
}

bool dq_nsbmd_draw_commands(const dq_nsbmd *bmd, const dq_nsbmd_model *model,
                            dq_nsbmd_draw *out, unsigned max, unsigned *count,
                            dq_nsbmd_cmd_diagnostic *diagnostic,
                            dq_nsbmd_error *error) {
    dq_nsbmd_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_NSBMD_OK;
    if (bmd == NULL || model == NULL || out == NULL || count == NULL) {
        *error = DQ_NSBMD_ERR_SHORT;
        return false;
    }
    *count = 0u;
    if (model->render_cmds_offset == 0u) {
        return true;
    }
    const uint64_t start = (uint64_t)model->offset + model->render_cmds_offset;
    const uint64_t limit = (uint64_t)model->offset + model->size;
    if (!in_range(start, 1u, bmd->size) || limit > bmd->size || start >= limit) {
        *error = DQ_NSBMD_ERR_RANGE;
        return false;
    }
    uint64_t at = start;
    unsigned material = 0u;
    for (;;) {
        if (at >= limit) {
            *error = DQ_NSBMD_ERR_COMMAND; /* no End command inside the model */
            return false;
        }
        const uint8_t opcode = bmd->data[at];
        if (diagnostic != NULL) {
            diagnostic->opcode = opcode;
            diagnostic->offset = at - (uint64_t)model->offset;
        }
        unsigned params = 0u;
        if (opcode == 0x09u) {
            /* Calculate Skinning Equation: store_index, count, then three
             * parameters per term (nsbmd_docs). */
            if (!in_range(at, 3u, limit)) {
                *error = DQ_NSBMD_ERR_RANGE;
                return false;
            }
            params = 2u + 3u * bmd->data[at + 2u];
        } else if (!command_params(opcode, &params)) {
            *error = DQ_NSBMD_ERR_COMMAND;
            return false;
        }
        if (!in_range(at, 1u + params, limit)) {
            *error = DQ_NSBMD_ERR_RANGE;
            return false;
        }
        if (opcode == 0x01u) {
            return true;
        }
        if (opcode == 0x04u || opcode == 0x24u || opcode == 0x44u) {
            material = bmd->data[at + 1u];
        } else if (opcode == 0x05u) {
            if (*count >= max) {
                *error = DQ_NSBMD_ERR_TOO_MANY;
                return false;
            }
            out[*count].mesh = bmd->data[at + 1u];
            out[*count].material = (uint8_t)material;
            *count += 1u;
        }
        at += 1u + params;
    }
}
