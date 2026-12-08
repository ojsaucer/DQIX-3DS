/* Headless check of the textured NSBMD path on real game data.
 *
 *   build/host/nsbmd_textured MODEL.nsbmd [--nsbtx SET.nsbtx] [--material N]
 *
 * What it exercises is exactly what the PICA200 view does before the GPU is
 * involved: parse the BMD0 container, decode the shape's display list into
 * positions/UVs, read the render command list, resolve material N's texture and
 * palette through the model's own pairing lists, and decode the texture to
 * RGBA8 through the NSBTX reader. Two FNV-1a 64 digests make the result
 * comparable run to run: one over the decoded vertex stream, one over the
 * RGBA8 texels.
 *
 * It draws nothing. The GPU path (citro2d + `dq_tex_rgba8_tiled`) is device
 * code and stays `implemented-unverified` until a hardware run; this tool is
 * the host half that says the data reaching it is the game's own, decoded.
 *
 * Files are read in place and never copied; only counts and digests are
 * printed, so nothing ROM-derived is written anywhere.
 */
#include "dqix3ds/lz.h"
#include "dqix3ds/nsbmd.h"
#include "dqix3ds/nsbtx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fnv1a64(const void *bytes, size_t size) {
    const uint8_t *p = (const uint8_t *)bytes;
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < size; ++i) {
        hash ^= p[i];
        hash *= 1099511628211ull;
    }
    return hash;
}


/* ── container handling ───────────────────────────────────────────────
 * DQIX keeps models inside NARC archives, and a member may be LZ10-compressed
 * (the enemy and chara .chr files). One member becomes the stream this
 * tool parses; the tag is searched inside each member, so a .pac holding
 * several subfiles works too. Decompressed buffers are owned here and freed at
 * exit; nothing is written to disk.
 */
static uint8_t *g_owned[4];
static unsigned g_owned_count;

static void release_owned(void) {
    for (unsigned i = 0; i < g_owned_count; ++i) {
        free(g_owned[i]);
    }
    g_owned_count = 0u;
}

static const uint8_t *member_payload(const uint8_t *member, size_t size,
                                     size_t *out_size, bool *compressed) {
    *compressed = false;
    if (size >= 4u && member[0] == 0x10u) {
        const size_t declared = ((size_t)member[1] << 16) |
                                ((size_t)member[2] << 8) | (size_t)member[3];
        if (declared == 0u || declared > DQ_LZ10_MAX_OUTPUT) {
            return NULL;
        }
        uint8_t *out = (uint8_t *)malloc(declared);
        if (out == NULL) {
            return NULL;
        }
        size_t written = 0u;
        if (dq_lz10_decompress(member, size, out, declared, &written) !=
                DQ_LZ_OK || written != declared) {
            free(out);
            return NULL;
        }
        if (g_owned_count < sizeof g_owned / sizeof g_owned[0]) {
            g_owned[g_owned_count++] = out;
        }
        *out_size = written;
        *compressed = true;
        return out;
    }
    *out_size = size;
    return member;
}

typedef struct scan_blob {
    const uint8_t *bytes;
    size_t size;
    int member;
    bool compressed;
    bool narc;
} scan_blob;

static bool contains_tag(const uint8_t *bytes, size_t size, const char *tag) {
    for (size_t i = 0u; i + 4u <= size; ++i) {
        if (memcmp(bytes + i, tag, 4u) == 0) {
            return true;
        }
    }
    return false;
}

/* Finds the first stream that holds `tag`: the file itself, a NARC member, or
 * one member's uncompressed bytes. */
static bool pick_stream(const uint8_t *file, size_t size, const char *tag,
                        scan_blob *out) {
    out->bytes = NULL;
    out->size = 0u;
    out->member = -1;
    out->compressed = false;
    out->narc = false;
    if (contains_tag(file, size, tag)) {
        out->bytes = file;
        out->size = size;
        return true;
    }
    if (size < 0x10u || memcmp(file, "NARC", 4u) != 0) {
        return false;
    }
    out->narc = true;
    size_t pos = 0x10u;
    const uint8_t *gimf = NULL;
    size_t gimf_size = 0u;
    size_t btaf = 0u;
    while (pos + 8u <= size) {
        const uint8_t *magic = file + pos;
        const size_t chunk = (size_t)file[pos + 4u] |
                             ((size_t)file[pos + 5u] << 8) |
                             ((size_t)file[pos + 6u] << 16) |
                             ((size_t)file[pos + 7u] << 24);
        if (chunk < 8u || pos + chunk > size) {
            break;
        }
        if (memcmp(magic, "BTAF", 4u) == 0) {
            btaf = pos + 8u;
        } else if (memcmp(magic, "GMIF", 4u) == 0) {
            gimf = file + pos + 8u;
            gimf_size = chunk - 8u;
        }
        pos += chunk + (chunk & 3u ? 4u - (chunk & 3u) : 0u);
    }
    if (gimf == NULL || btaf == 0u) {
        return false;
    }
    const size_t count = (size_t)file[btaf] | ((size_t)file[btaf + 1u] << 8);
    for (size_t i = 0u; i < count; ++i) {
        const size_t entry = btaf + 4u + i * 8u;
        if (entry + 8u > size) {
            return false;
        }
        const size_t start = (size_t)file[entry] |
                             ((size_t)file[entry + 1u] << 8) |
                             ((size_t)file[entry + 2u] << 16) |
                             ((size_t)file[entry + 3u] << 24);
        const size_t end = (size_t)file[entry + 4u] |
                           ((size_t)file[entry + 5u] << 8) |
                           ((size_t)file[entry + 6u] << 16) |
                           ((size_t)file[entry + 7u] << 24);
        if (end <= start || start >= gimf_size || end > gimf_size) {
            continue;
        }
        size_t payload_size = 0u;
        bool compressed = false;
        const uint8_t *payload = member_payload(gimf + start, end - start,
                                                &payload_size, &compressed);
        if (payload != NULL && contains_tag(payload, payload_size, tag)) {
            out->bytes = payload;
            out->size = payload_size;
            out->member = (int)i;
            out->compressed = compressed;
            return true;
        }
    }
    return false;
}

static uint8_t *read_whole(const char *path, size_t *out_size) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return NULL;
    }
    long size = -1;
    if (fseek(fp, 0, SEEK_END) == 0) {
        size = ftell(fp);
    }
    rewind(fp);
    if (size <= 0) {
        fclose(fp);
        return NULL;
    }
    uint8_t *bytes = (uint8_t *)malloc((size_t)size);
    if (bytes != NULL && fread(bytes, 1, (size_t)size, fp) != (size_t)size) {
        free(bytes);
        bytes = NULL;
    }
    fclose(fp);
    if (bytes != NULL) {
        *out_size = (size_t)size;
    }
    return bytes;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s MODEL.nsbmd [--nsbtx SET.nsbtx] "
                        "[--material N]\n", argv[0]);
        return 2;
    }
    const char *model_path = argv[1];
    const char *set_path = NULL;
    unsigned material = 0u;
    unsigned material_from_cli = 0u;
    for (int i = 2; i < argc; ++i) {
        if (strcmp(argv[i], "--nsbtx") == 0 && i + 1 < argc) {
            set_path = argv[++i];
        } else if (strcmp(argv[i], "--material") == 0 && i + 1 < argc) {
            material = (unsigned)strtoul(argv[++i], NULL, 0);
            material_from_cli = 1u;
        } else {
            fprintf(stderr, "unknown option: %s\n", argv[i]);
            return 2;
        }
    }

    size_t size = 0u;
    uint8_t *bytes = read_whole(model_path, &size);
    if (bytes == NULL) {
        printf("model   unreadable: %s\n", model_path);
        return 1;
    }
    printf("model   %s %u bytes\n", model_path, (unsigned)size);

    /* DQIX keeps its BMD0 inside containers and members can be LZ10-compressed,
     * so the stamp is located through the archive rather than assumed at 0. */
    scan_blob bmd_blob;
    if (!pick_stream(bytes, size, "BMD0", &bmd_blob)) {
        printf("model   no BMD0 in the file or any member\n");
        free(bytes);
        return 1;
    }
    if (bmd_blob.member >= 0) {
        printf("model   BMD0 in member %d (%s, %u bytes)\n", bmd_blob.member,
               bmd_blob.compressed ? "LZ10" : "stored",
               (unsigned)bmd_blob.size);
    }
    size_t at = 0u;
    while (at + 4u <= bmd_blob.size &&
           memcmp(bmd_blob.bytes + at, "BMD0", 4u) != 0) {
        ++at;
    }
    const uint8_t *bmd_bytes = bmd_blob.bytes + at;
    const size_t bmd_size = bmd_blob.size - at;

    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    if (!dq_nsbmd_parse(bmd_bytes, bmd_size, &bmd, &err)) {
        printf("model   parse failed: %s\n", dq_nsbmd_error_name(err));
        free(bytes);
        return 1;
    }
    /* Model 0 is not always the drawable one: several containers start with an
     * empty model and put the shape on a later one. Pick the first model that
     * has a shape, and say which index it was. */
    unsigned model_index = 0u;
    while (model_index < bmd.model_count &&
           bmd.models[model_index].num_shapes == 0u) {
        ++model_index;
    }
    if (model_index >= bmd.model_count) {
        printf("model   %u model(s), none with a shape\n",
               (unsigned)bmd.model_count);
        free(bytes);
        return 1;
    }
    const dq_nsbmd_model *model = &bmd.models[model_index];
    printf("model   using model %u\n", model_index);
    printf("bmd0    v%u models=%u shapes=%u vertices=%u triangles=%u "
           "materials=%u\n",
           (unsigned)bmd.version, (unsigned)bmd.model_count,
           (unsigned)model->num_shapes, (unsigned)model->num_vertices,
           (unsigned)model->num_triangles, (unsigned)model->num_materials);
    if (model->num_shapes == 0u) {
        printf("model   no shape\n");
        free(bytes);
        return 1;
    }

    /* What the model actually draws decides which shape and material to
     * follow, and where its texture set lives. A container's models each carry
     * their own TEX0 chunk, and the drawn material is bound by the command list
     * rather than implied by material 0, so this walks the draws and takes the
     * first one whose texture resolves in some TEX0 of the container. */
    dq_nsbmd_draw draws[DQ_NSBMD_MAX_DRAWS];
    unsigned draw_count = 0u;
    dq_nsbmd_cmd_diagnostic diag;
    memset(&diag, 0, sizeof diag);
    if (!dq_nsbmd_draw_commands(&bmd, model, draws, DQ_NSBMD_MAX_DRAWS,
                               &draw_count, &diag, &err)) {
        printf("draws   command list failed at opcode 0x%02X (+0x%llX): %s\n",
               (unsigned)diag.opcode, (unsigned long long)diag.offset,
               dq_nsbmd_error_name(err));
        free(bytes);
        return 1;
    }
    printf("draws   %u\n", draw_count);

    static dq_nsbmd_pairing tex_pairs[DQ_NSBMD_MAX_PAIRINGS];
    static dq_nsbmd_pairing pal_pairs[DQ_NSBMD_MAX_PAIRINGS];
    unsigned tex_count = 0u;
    unsigned pal_count = 0u;
    if (!dq_nsbmd_material_pairings(&bmd, model, false, tex_pairs,
                                    DQ_NSBMD_MAX_PAIRINGS, &tex_count, &err) ||
        !dq_nsbmd_material_pairings(&bmd, model, true, pal_pairs,
                                    DQ_NSBMD_MAX_PAIRINGS, &pal_count, &err)) {
        printf("pair    pairing lists failed: %s\n",
               dq_nsbmd_error_name(err));
        free(bytes);
        return 1;
    }

    /* Candidate texture sets: a --nsbtx file, then every TEX0 stamp in the
     * container (the model's own chunk is one of them). */
    size_t set_size = 0u;
    uint8_t *set_bytes = set_path != NULL ? read_whole(set_path, &set_size)
                                          : NULL;
    const uint8_t *set_candidates[8];
    size_t set_lens[8];
    unsigned set_n = 0u;
    if (set_bytes != NULL) {
        set_candidates[set_n] = set_bytes;
        set_lens[set_n] = set_size;
        ++set_n;
    }
    for (size_t stamp_at = 0u; stamp_at + 4u <= size && set_n < 8u;
         ++stamp_at) {
        if (memcmp(bytes + stamp_at, "TEX0", 4u) == 0) {
            set_candidates[set_n] = bytes + stamp_at;
            set_lens[set_n] = size - stamp_at;
            ++set_n;
            stamp_at += 3u;
        }
    }
    if (set_n == 0u) {
        printf("tex     no texture set: no TEX0 in the container, no --nsbtx\n");
        free(bytes);
        return 0;
    }

    dq_nsbtx set;
    int texture = -1;
    int palette = -1;
    unsigned shape_index = 0u;
    unsigned drawn_material = material;
    long set_at = -1;
    const unsigned tries = draw_count > 0u ? draw_count : 1u;
    for (unsigned d = 0; d < tries && texture < 0; ++d) {
        const unsigned mesh_i = draw_count > 0u ? draws[d].mesh : 0u;
        const unsigned mat = (material_from_cli != 0u || draw_count == 0u)
                                 ? material
                                 : draws[d].material;
        if (mesh_i >= model->num_shapes) {
            continue;
        }
        const int tp = dq_nsbmd_pairing_for_material(tex_pairs, tex_count, mat);
        if (tp < 0) {
            continue;
        }
        for (unsigned s = 0; s < set_n && texture < 0; ++s) {
            dq_nsbtx candidate;
            dq_nsbtx_error cerr = DQ_NSBTX_ERR_SHORT;
            if (!dq_nsbtx_parse(set_candidates[s], set_lens[s], &candidate,
                               &cerr)) {
                continue;
            }
            const int found =
                dq_nsbtx_find_texture(&candidate, tex_pairs[tp].name);
            if (found < 0) {
                continue;
            }
            set = candidate;
            texture = found;
            shape_index = mesh_i;
            drawn_material = mat;
            set_at = (long)s;
            palette = -1;
            const int pp =
                dq_nsbmd_pairing_for_material(pal_pairs, pal_count, mat);
            if (pp >= 0) {
                for (unsigned k = 0; k < set.palette_count; ++k) {
                    if (strncmp(set.palettes[k].name, pal_pairs[pp].name,
                                DQ_NSBTX_NAME_SIZE) == 0) {
                        palette = (int)k;
                        break;
                    }
                }
            }
            if (palette < 0 && set.palette_count > 0u) {
                palette = 0;
            }
        }
    }
    if (texture < 0) {
        /* Not a tool failure: some containers (the icon atlas, for one) name a
         * texture their own TEX0 chunks do not carry, so the set lives
         * elsewhere. Say which of the two it is rather than a generic miss. */
        const int tp0 = dq_nsbmd_pairing_for_material(tex_pairs, tex_count,
                                                      material);
        if (tp0 < 0) {
            printf("tex     material %u has no texture pairing (%u pairings)\n",
                   material, tex_count);
        } else {
            printf("tex     pairing '%s' is in none of the container's %u "
                   "TEX0 set(s)\n", tex_pairs[tp0].name, set_n);
        }
        free(set_bytes);
        free(bytes);
        return 0;
    }
    printf("drawn   shape %u material %u, TEX0 set %ld\n", shape_index,
           drawn_material, set_at);

    static dq_mesh mesh;
    dq_mesh_error merr = DQ_MESH_ERR_STATE;
    dq_mesh_cmd_diagnostic mdiag;
    memset(&mdiag, 0, sizeof mdiag);
    if (!dq_nsbmd_decode_shape_ex(&bmd, model, &model->shapes[shape_index],
                                 &mesh, &merr, &mdiag)) {
        printf("mesh    '%s' decode failed: %s (opcode 0x%02X at +0x%llX)\n",
               model->shapes[shape_index].name, dq_mesh_error_name(merr),
               (unsigned)mdiag.opcode, (unsigned long long)mdiag.offset);
        free(bytes);
        return 1;
    }
    printf("mesh    '%s' vertices=%u indices=%u digest=0x%016llX\n",
           model->shapes[shape_index].name, mesh.vertex_count,
           mesh.index_count,
           (unsigned long long)fnv1a64(mesh.vertices,
                                       mesh.vertex_count * sizeof *mesh.vertices));
    printf("pair    material %u -> texture '%s', palette %d of %u\n",
           drawn_material, set.textures[texture].name, palette,
           (unsigned)set.palette_count);

    const dq_nsbtx_texture *t = &set.textures[texture];
    const size_t need = (size_t)t->width * t->height * 4u;
    uint8_t *rgba = (uint8_t *)malloc(need);
    dq_tex_error terr = DQ_TEX_OK;
    if (rgba == NULL) {
        printf("tex     out of memory for %ux%u\n", t->width, t->height);
        free(set_bytes);
        free(bytes);
        return 1;
    }
    if (!dq_nsbtx_decode_rgba8(&set, t, palette, rgba, &terr)) {
        printf("tex     '%s' %ux%u format %u not decoded: %s\n", t->name,
               t->width, t->height, (unsigned)t->format,
               dq_tex_error_name(terr));
        free(rgba);
        free(set_bytes);
        free(bytes);
        return 1;
    }
    printf("tex     '%s' %ux%u format %u palette=%d digest=0x%016llX\n",
           t->name, t->width, t->height, (unsigned)t->format, palette,
           (unsigned long long)fnv1a64(rgba, need));
    free(rgba);
    free(set_bytes);
    free(bytes);
    release_owned();
    return 0;
}
