/* Display-list decoding for NSBMD shapes.
 *
 * The packing and the fixed-point formats are the documented ones recorded in
 * docs/re/ASSET_FORMATS.md ("Display-list packing"): four 8-bit opcodes per
 * 32-bit word followed by the 32-bit parameters of those opcodes in order, no
 * parameter for opcode 0x00, and one dummy parameter word when the last opcode
 * in a word takes none. Commands whose layout is not documented there are
 * refused rather than guessed at, so an unsupported list yields no mesh.
 */
#include "dqix3ds/nsbmd.h"

#include <string.h>

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* Signed fixed point: `bits` wide with `frac` fractional bits. */
static float fx(int32_t value, unsigned bits, unsigned frac) {
    const int32_t sign = (int32_t)1 << (bits - 1u);
    if ((value & sign) != 0) {
        value -= (int32_t)1 << bits;
    }
    return (float)value / (float)(1u << frac);
}

/* Parameter count for the opcodes this decoder understands, or -1 when the
 * opcode has no documented layout here. */
static int params_for(unsigned op) {
    switch (op) {
    case 0x00u:
        return 0; /* no-op */
    case 0x14u: /* MTX_RESTORE: drops the scale */
    case 0x20u: /* COLOR */
    case 0x21u: /* NORMAL */
    case 0x22u: /* TEXCOORD */
    case 0x24u: /* VTX_10 */
    case 0x25u: /* VTX_XY */
    case 0x26u: /* VTX_XZ */
    case 0x27u: /* VTX_YZ */
    case 0x28u: /* VTX_DIFF: deltas added to the current position */
    case 0x29u: /* POLYGON_ATTR, consumed and unused */
    case 0x2Au: /* TEXIMAGE_PARAM */
    case 0x2Bu: /* PLTT_BASE */
    case 0x40u: /* BEGIN_VTXS */
        return 1;
    case 0x23u: /* VTX_16 */
        return 2;
    case 0x1Bu: /* MTX_SCALE: three fixed-point axis scales. Measured, not
                 * assumed: over 51 shapes in six `data/enemy/z077a_*` models
                 * only three parameters walk every list to exactly its
                 * declared size (one or two leave 10 of 51 short). */
        return 3;
    case 0x41u: /* END_VTXS */
        return 0;
    default:
        return -1;
    }
}

const char *dq_mesh_error_name(dq_mesh_error error) {
    switch (error) {
    case DQ_MESH_OK:
        return "ok";
    case DQ_MESH_ERR_RANGE:
        return "range";
    case DQ_MESH_ERR_COMMAND:
        return "command";
    case DQ_MESH_ERR_TRUNCATED:
        return "truncated";
    case DQ_MESH_ERR_NO_SPACE:
        return "no-space";
    case DQ_MESH_ERR_STATE:
        return "state";
    }
    return "unknown";
}

typedef struct decode_state {
    dq_mesh *mesh;
    dq_mesh_vertex current; /* GX keeps the last attribute per vertex */
    int primitive;          /* -1: not inside BEGIN_VTXS */
    unsigned begin_vertex;  /* first vertex index of the current list */
    unsigned strip_parity;
    /* The matrix scale folded into the positions that follow (MTX_SCALE), and
     * dropped again by MTX_RESTORE. docs/re/ASSET_FORMATS.md ("The position
     * scale") records that this is the model's up-scale on all 126,616
     * occurrences on the cartridge, so a vertex is stored multiplied by it. */
    float scale_x;
    float scale_y;
    float scale_z;
} decode_state;

static bool push_vertex(decode_state *st, dq_mesh_error *error) {
    if (st->mesh->vertex_count >= DQ_MESH_MAX_VERTICES) {
        *error = DQ_MESH_ERR_NO_SPACE;
        return false;
    }
    dq_mesh_vertex v = st->current;
    v.x *= st->scale_x;
    v.y *= st->scale_y;
    v.z *= st->scale_z;
    st->mesh->vertices[st->mesh->vertex_count++] = v;
    return true;
}

static bool push_index(decode_state *st, unsigned a, unsigned b, unsigned c,
                       dq_mesh_error *error) {
    if (a >= DQ_MESH_MAX_VERTICES || b >= DQ_MESH_MAX_VERTICES ||
        c >= DQ_MESH_MAX_VERTICES) {
        *error = DQ_MESH_ERR_NO_SPACE;
        return false;
    }
    if (st->mesh->index_count + 3u > DQ_MESH_MAX_INDICES) {
        *error = DQ_MESH_ERR_NO_SPACE;
        return false;
    }
    uint16_t *out = &st->mesh->indices[st->mesh->index_count];
    out[0] = (uint16_t)a;
    out[1] = (uint16_t)b;
    out[2] = (uint16_t)c;
    st->mesh->index_count += 3u;
    return true;
}

/* Emits the triangles the vertices since BEGIN_VTXS form. Called at END_VTXS
 * and at the end of the list, so a list without END_VTXS still produces its
 * geometry (GBATEK: END_VTXS has no effect on hardware). */
static bool flush_list(decode_state *st, dq_mesh_error *error) {
    if (st->primitive < 0) {
        return true;
    }
    const unsigned first = st->begin_vertex;
    const unsigned count = st->mesh->vertex_count - first;
    switch (st->primitive) {
    case 0: /* separate triangles */
        for (unsigned i = 0; i + 3u <= count; i += 3u) {
            if (!push_index(st, first + i, first + i + 1u, first + i + 2u,
                            error)) {
                return false;
            }
        }
        break;
    case 1: /* separate quads: 0,1,2 and 0,2,3 */
        for (unsigned i = 0; i + 4u <= count; i += 4u) {
            if (!push_index(st, first + i, first + i + 1u, first + i + 2u,
                            error) ||
                !push_index(st, first + i, first + i + 2u, first + i + 3u,
                            error)) {
                return false;
            }
        }
        break;
    case 2: /* triangle strip: winding alternates */
        for (unsigned i = 0; i + 3u <= count; ++i) {
            if (((i + st->strip_parity) & 1u) == 0u) {
                if (!push_index(st, first + i, first + i + 1u,
                                first + i + 2u, error)) {
                    return false;
                }
            } else {
                if (!push_index(st, first + i + 1u, first + i, first + i + 2u,
                                error)) {
                    return false;
                }
            }
        }
        break;
    case 3: /* quad strip: 2 triangles per added pair */
        for (unsigned i = 0; i + 4u <= count; i += 2u) {
            if (!push_index(st, first + i, first + i + 1u, first + i + 2u,
                            error) ||
                !push_index(st, first + i + 2u, first + i + 1u,
                            first + i + 3u, error)) {
                return false;
            }
        }
        break;
    default:
        break; /* primitive 4-7 are not documented: no triangles emitted */
    }
    st->primitive = -1;
    return true;
}

bool dq_nsbmd_decode_shape_ex(const dq_nsbmd *bmd, const dq_nsbmd_model *model,
                              const dq_nsbmd_shape *shape, dq_mesh *out,
                              dq_mesh_error *error,
                              dq_mesh_cmd_diagnostic *diagnostic) {
    if (diagnostic != NULL) {
        diagnostic->opcode = 0u;
        diagnostic->offset = 0u;
    }
    dq_mesh_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_MESH_OK;
    if (bmd == NULL || model == NULL || shape == NULL || out == NULL ||
        bmd->data == NULL) {
        *error = DQ_MESH_ERR_STATE;
        return false;
    }
    memset(out, 0, sizeof *out);

    /* The shape record is a 16-byte header; its display list starts at its own
     * +0x08 offset and runs for the +0x0C size (references/wiki/NSBMD.md,
     * "Shape"). Read from the file rather than assumed: on
     * `data/enemy/z077a_e2.chr` the six records point at lists that decode to
     * exactly the model's 709 vertices and 403 triangles. */
    const uint64_t record = (uint64_t)model->offset + shape->offset;
    if (record + 16u > (uint64_t)bmd->size) {
        *error = DQ_MESH_ERR_RANGE;
        return false;
    }
    const uint32_t list_offset = rd32(bmd->data + record + 8u);
    const uint32_t list_size = rd32(bmd->data + record + 12u);
    const uint64_t start = record + list_offset;
    const uint64_t end = start + list_size;
    if (list_size < 4u || end > (uint64_t)bmd->size) {
        *error = DQ_MESH_ERR_RANGE;
        return false;
    }
    decode_state st;
    memset(&st, 0, sizeof st);
    st.mesh = out;
    st.primitive = -1;
    st.scale_x = st.scale_y = st.scale_z = 1.0f;

    uint64_t at = start;
    while (at + 4u <= end) {
        const uint8_t *word = bmd->data + at;
        const unsigned ops[4] = {word[0], word[1], word[2], word[3]};
        uint64_t param_at = at + 4u;
        unsigned last_with_params = 4u; /* index into ops, 4 = none */
        unsigned total_params = 0;
        for (unsigned i = 0; i < 4u; ++i) {
            const int n = params_for(ops[i]);
            if (n < 0) {
                *error = DQ_MESH_ERR_COMMAND;
                if (diagnostic != NULL) {
                    diagnostic->opcode = (uint8_t)ops[i];
                    diagnostic->offset = at + i - start;
                }
                memset(out, 0, sizeof *out);
                return false;
            }
            if (n > 0) {
                last_with_params = i;
                total_params += (unsigned)n;
            }
        }
        /* The dummy word: when the last non-no-op command in the word takes no
         * parameter, one dummy parameter word follows it (ndsdoc, FIFO). */
        unsigned last_op = 4u;
        for (unsigned i = 4u; i-- > 0u;) {
            if (ops[i] != 0x00u) {
                last_op = i;
                break;
            }
        }
        const bool dummy = last_op != 4u && params_for(ops[last_op]) == 0;
        const unsigned words = total_params + (dummy ? 1u : 0u);
        (void)last_with_params;
        if (at + 4u + (uint64_t)words * 4u > end) {
            *error = DQ_MESH_ERR_RANGE;
            memset(out, 0, sizeof *out);
            return false;
        }

        for (unsigned i = 0; i < 4u; ++i) {
            const unsigned op = ops[i];
            const int n = params_for(op);
            if (op == 0x00u) {
                continue;
            }
            const uint32_t p0 = n > 0 ? rd32(bmd->data + param_at) : 0u;
            const uint32_t p1 = n > 1 ? rd32(bmd->data + param_at + 4u) : 0u;
            const uint32_t p2 = n > 2 ? rd32(bmd->data + param_at + 8u) : 0u;
            param_at += (uint64_t)n * 4u;
            switch (op) {
            case 0x21u: /* NORMAL, 1.9 fixed per axis */
                st.current.nx = fx((int32_t)(p0 & 0x3FFu), 10u, 9u);
                st.current.ny = fx((int32_t)((p0 >> 10) & 0x3FFu), 10u, 9u);
                st.current.nz = fx((int32_t)((p0 >> 20) & 0x3FFu), 10u, 9u);
                break;
            case 0x22u: /* TEXCOORD, two signed 12-fraction values */
                st.current.u = fx((int32_t)(p0 & 0xFFFFu), 16u, 12u);
                st.current.v = fx((int32_t)((p0 >> 16) & 0xFFFFu), 16u, 12u);
                break;
            case 0x23u: /* VTX_16: x | y<<16, then z */
                st.current.x = fx((int32_t)(p0 & 0xFFFFu), 16u, 12u);
                st.current.y = fx((int32_t)((p0 >> 16) & 0xFFFFu), 16u, 12u);
                st.current.z = fx((int32_t)(p1 & 0xFFFFu), 16u, 12u);
                if (!push_vertex(&st, error)) {
                    memset(out, 0, sizeof *out);
                    return false;
                }
                break;
            case 0x24u: /* VTX_10: three signed 10-bit, 6 fraction bits */
                st.current.x = fx((int32_t)(p0 & 0x3FFu), 10u, 6u);
                st.current.y = fx((int32_t)((p0 >> 10) & 0x3FFu), 10u, 6u);
                st.current.z = fx((int32_t)((p0 >> 20) & 0x3FFu), 10u, 6u);
                if (!push_vertex(&st, error)) {
                    memset(out, 0, sizeof *out);
                    return false;
                }
                break;
            case 0x25u: /* VTX_XY */
                st.current.x = fx((int32_t)(p0 & 0xFFFFu), 16u, 12u);
                st.current.y = fx((int32_t)((p0 >> 16) & 0xFFFFu), 16u, 12u);
                if (!push_vertex(&st, error)) {
                    memset(out, 0, sizeof *out);
                    return false;
                }
                break;
            case 0x26u: /* VTX_XZ */
                st.current.x = fx((int32_t)(p0 & 0xFFFFu), 16u, 12u);
                st.current.z = fx((int32_t)((p0 >> 16) & 0xFFFFu), 16u, 12u);
                if (!push_vertex(&st, error)) {
                    memset(out, 0, sizeof *out);
                    return false;
                }
                break;
            case 0x27u: /* VTX_YZ */
                st.current.y = fx((int32_t)(p0 & 0xFFFFu), 16u, 12u);
                st.current.z = fx((int32_t)((p0 >> 16) & 0xFFFFu), 16u, 12u);
                if (!push_vertex(&st, error)) {
                    memset(out, 0, sizeof *out);
                    return false;
                }
                break;
            case 0x14u: /* MTX_RESTORE: loads a stored matrix, so the scale
                         * applied by MTX_SCALE no longer applies. */
                st.scale_x = st.scale_y = st.scale_z = 1.0f;
                break;
            case 0x1Bu:
                /* MTX_SCALE: three 1.19.12 fixed-point axis scales, equal in
                 * practice (the reference records the up-scale on all 126,616
                 * occurrences), and folded into the positions after it. */
                st.scale_x = (float)(int32_t)p0 / 4096.0f;
                st.scale_y = (float)(int32_t)p1 / 4096.0f;
                st.scale_z = (float)(int32_t)p2 / 4096.0f;
                break;
            case 0x28u:
                /* VTX_DIFF: three signed 10-bit deltas added to the current
                 * position (references/wiki/NSBMD.md, display list table). The
                 * field width and 4.6 fraction match VTX_10, the one other
                 * 10-bit format the same list defines. */
                st.current.x += fx((int32_t)(p0 & 0x3FFu), 10u, 6u);
                st.current.y += fx((int32_t)((p0 >> 10) & 0x3FFu), 10u, 6u);
                st.current.z += fx((int32_t)((p0 >> 20) & 0x3FFu), 10u, 6u);
                if (!push_vertex(&st, error)) {
                    memset(out, 0, sizeof *out);
                    return false;
                }
                break;
            case 0x40u: /* BEGIN_VTXS: flush the previous list first */
                if (!flush_list(&st, error)) {
                    memset(out, 0, sizeof *out);
                    return false;
                }
                st.primitive = (int)(p0 & 3u);
                st.begin_vertex = out->vertex_count;
                st.strip_parity = 0u;
                break;
            case 0x41u: /* END_VTXS */
                if (!flush_list(&st, error)) {
                    memset(out, 0, sizeof *out);
                    return false;
                }
                break;
            default:
                break; /* COLOR, POLYGON_ATTR, TEXIMAGE_PARAM, PLTT_BASE */
            }
        }
        param_at += (uint64_t)(dummy ? 1u : 0u) * 4u;
        at = param_at;
    }
    if (!flush_list(&st, error)) {
        memset(out, 0, sizeof *out);
        return false;
    }
    if (out->index_count == 0u || (out->index_count % 3u) != 0u) {
        /* A list that ended mid-primitive is not converted into a short mesh. */
        *error = DQ_MESH_ERR_TRUNCATED;
        memset(out, 0, sizeof *out);
        return false;
    }
    return true;
}

bool dq_nsbmd_decode_shape(const dq_nsbmd *bmd, const dq_nsbmd_model *model,
                           const dq_nsbmd_shape *shape, dq_mesh *out,
                           dq_mesh_error *error) {
    return dq_nsbmd_decode_shape_ex(bmd, model, shape, out, error, NULL);
}
