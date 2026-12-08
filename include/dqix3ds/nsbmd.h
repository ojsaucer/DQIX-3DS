/* NSBMD (BMD0/MDL0) reader: the on-disk model container, as a view.
 *
 * WHY THIS EXISTS
 *
 * Priority 8 needs a real Dragon Quest IX model on the PICA200, and the project
 * has no model path at all: the only PICA200 code today draws one `.spr`
 * sprite (src/ctr/spr_view.c). Before any vertex reaches the GPU the container
 * has to be read correctly, and that reading has to be verified on the host —
 * the parser must never be debugged against the owner's ROM.
 *
 * WHAT IS MODELLED
 *
 * The layout is GBATEK's, not a guess (problemkaputt.de, "DS Files - 3D Video
 * BMD0") cross-checked against the game's own runtime mirror in
 * references/dqix-decomp/include/NitroSDK/Graphics3D/Model.h, whose field order
 * matches the on-disk model header:
 *
 *   container  0x00 stamp "BMD0", 0x04 u16 bom 0xFEFF, 0x06 u16 version,
 *              0x08 u32 file size, 0x0C u16 header size (0x10), 0x0E u16 chunk
 *              count, 0x10 u32 MDL0 offset, 0x14 u32 TEX0 offset (chunk count 2)
 *   MDL0       0x00 stamp "MDL0", 0x04 u32 size, 0x08 dictionary whose data
 *              entries are u32 offsets to models, relative to MDL0
 *   dict       0x00 u8 revision, 0x01 u8 N, 0x02 u16 size, 0x04 u16 tree offset
 *              (0x08), 0x06 u16 data-section offset; at the data section
 *              0x00 u16 entry size, 0x02 u16 data-info size (4 + N*entry), then
 *              N data entries, then N name strings of 16 bytes, NUL padded
 *   model      0x00 u32 size, 0x04 u32 render-command list, 0x08 u32 material
 *              list, 0x0C u32 mesh list, 0x10 u32 inverse-bind list,
 *              0x17 u8 bone-matrix count, 0x18 u8 material count,
 *              0x19 u8 mesh count, 0x1A u8[2] unknown, 0x1C fx32 up scale,
 *              0x20 fx32 down scale,
 *              0x20 fx32 inverse scale, 0x24 u16 vertices, 0x26 u16 polygons,
 *              0x28 u16 triangles, 0x2A u16 quads, 0x2C..0x37 fx16 bounding
 *              box (x, y, z, xSize, ySize, zSize), 0x38 fx32 box scale
 *
 * WHAT IS NOT MODELLED YET
 *
 * Geometry is not decoded here. A shape's display list (GX commands: VTXS,
 * TEXCOORD, NORMAL, VTX_16/VTX_10) and the material record's texture/palette
 * references are the next slice; this module stops at the container, the model
 * header and the shape dictionary, and says so instead of returning a mesh it
 * cannot fill. Nothing here reads a ROM: callers pass bytes they own.
 */
#ifndef DQIX3DS_NSBMD_H
#define DQIX3DS_NSBMD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_NSBMD_MAX_MODELS 4u
#define DQ_NSBMD_MAX_SHAPES 32u
#define DQ_NSBMD_NAME_SIZE 16u /* NNS names are 16 bytes, not NUL-terminated */

typedef enum dq_nsbmd_error {
    DQ_NSBMD_OK = 0,
    DQ_NSBMD_ERR_SHORT,       /* fewer bytes than the structure needs */
    DQ_NSBMD_ERR_STAMP,       /* not a BMD0/MDL0 container */
    DQ_NSBMD_ERR_BOM,         /* byte-order mark is not 0xFEFF */
    DQ_NSBMD_ERR_RANGE,       /* an offset points outside the buffer */
    DQ_NSBMD_ERR_DICT,        /* dictionary layout is inconsistent */
    DQ_NSBMD_ERR_TOO_MANY,    /* more models or shapes than this view holds */
    DQ_NSBMD_ERR_SHAPE_DICT,  /* shape dictionary data entry is not an offset */
    DQ_NSBMD_ERR_MATERIALS,   /* the material/pairing list is inconsistent */
    DQ_NSBMD_ERR_COMMAND      /* render command with no documented layout */
} dq_nsbmd_error;

typedef struct dq_nsbmd_shape {
    char name[DQ_NSBMD_NAME_SIZE + 1u]; /* NUL-terminated copy for callers */
    uint32_t offset; /* the shape record, from the model (already includes the
                      * shape dictionary's own offset: the dictionary's data
                      * entries are relative to the dictionary). The record's
                      * +0x08/+0x0C hold the display list's offset from the
                      * record and its size. */
} dq_nsbmd_shape;

typedef struct dq_nsbmd_model {
    uint32_t offset; /* from MDL0 */
    uint32_t size;
    uint32_t render_cmds_offset; /* 0x04: the render command list */
    uint32_t material_offset;    /* 0x08: the material list */
    uint32_t shape_dict_offset;  /* 0x0C: the mesh list (shapes are meshes) */
    uint32_t inverse_bind_offset;
    uint32_t model_scale; /* fx32: 1.0 == 4096 */
    uint16_t num_nodes;
    uint16_t num_materials;
    uint16_t num_shapes;
    uint16_t num_vertices;
    uint16_t num_polygons;
    uint16_t num_triangles;
    uint16_t num_quads;
    int16_t bounds[6]; /* fx16: x, y, z, xSize, ySize, zSize */
    unsigned shape_count;
    dq_nsbmd_shape shapes[DQ_NSBMD_MAX_SHAPES];
} dq_nsbmd_model;

typedef struct dq_nsbmd {
    const uint8_t *data;
    size_t size;
    uint16_t version;
    uint32_t file_size;   /* as recorded in the container header */
    uint32_t mdl0_offset; /* from the buffer start */
    uint32_t mdl0_size;
    bool has_tex0;
    uint32_t tex0_offset;
    unsigned model_count;
    dq_nsbmd_model models[DQ_NSBMD_MAX_MODELS];
} dq_nsbmd;

/* ── Shapes as meshes ──────────────────────────────────────────────────
 *
 * A shape's display list is decoded into triangles. Only the commands whose
 * parameter layouts are documented in docs/re/ASSET_FORMATS.md are accepted;
 * an unknown opcode fails the decode instead of being skipped, because a mesh
 * with silently missing vertices would draw as a wrong model rather than as an
 * error. Nothing is invented: an unsupported list returns no mesh. */
#define DQ_MESH_MAX_VERTICES 2048u
#define DQ_MESH_MAX_INDICES 6144u

typedef struct dq_mesh_vertex {
    float x, y, z;    /* 1.3.12 fixed point, divided by 4096 */
    float u, v;       /* TEXCOORD, 12 fractional bits */
    float nx, ny, nz; /* NORMAL, 1.9 fixed point */
} dq_mesh_vertex;

typedef struct dq_mesh {
    unsigned vertex_count;
    unsigned index_count;
    dq_mesh_vertex vertices[DQ_MESH_MAX_VERTICES];
    uint16_t indices[DQ_MESH_MAX_INDICES];
} dq_mesh;

typedef enum dq_mesh_error {
    DQ_MESH_OK = 0,
    DQ_MESH_ERR_RANGE,     /* display list runs past the buffer */
    DQ_MESH_ERR_COMMAND,   /* opcode with no documented layout here */
    DQ_MESH_ERR_TRUNCATED, /* list ends inside a primitive */
    DQ_MESH_ERR_NO_SPACE,  /* more vertices or indices than the mesh holds */
    DQ_MESH_ERR_STATE       /* NULL view, model or shape */
} dq_mesh_error;

const char *dq_mesh_error_name(dq_mesh_error error);

/* Where a refused display-list command was found: the opcode byte and its
 * offset from the model start. Filled only when the walk fails with
 * DQ_MESH_ERR_COMMAND, so a real file's unsupported opcode is reported as a
 * byte rather than described vaguely (CTR-255). */
typedef struct dq_mesh_cmd_diagnostic {
    uint8_t opcode;
    uint64_t offset; /* from the model start */
} dq_mesh_cmd_diagnostic;

/* Decodes `shape` of `model` (both from a successful dq_nsbmd_parse) into `out`.
 * `out` is cleared first. The display-list offset is relative to the model, as
 * the format stores it. */
bool dq_nsbmd_decode_shape(const dq_nsbmd *bmd, const dq_nsbmd_model *model,
                           const dq_nsbmd_shape *shape, dq_mesh *out,
                           dq_mesh_error *error);

/* Same decode, plus the failing command's opcode and offset when the list is
 * refused. `diagnostic` may be NULL. */
bool dq_nsbmd_decode_shape_ex(const dq_nsbmd *bmd, const dq_nsbmd_model *model,
                              const dq_nsbmd_shape *shape, dq_mesh *out,
                              dq_mesh_error *error,
                              dq_mesh_cmd_diagnostic *diagnostic);

/* ── Material -> texture/palette pairings ──────────────────────────────
 *
 * nsbmd_docs, "MaterialList": the list starts with two u16 offsets (texture
 * pairings, palette pairings, both relative to the MaterialList) followed by a
 * NameList of the materials. Each pairing is a NameList whose entries are
 * MaterialIdxList records: u16 offset (relative to the record), u8 count, u8
 * dummy, and the material indices themselves. The pairing's name is the
 * texture or palette name the materials use. */
#define DQ_NSBMD_MAX_PAIRINGS 64u

typedef struct dq_nsbmd_pairing {
    char name[DQ_NSBMD_NAME_SIZE + 1u];
    uint32_t materials;       /* bit i set: applies to material i (i < 32) */
    unsigned over_32;         /* indices >= 32 in this pairing, not masked */
} dq_nsbmd_pairing;

/* Reads one of the two pairing lists of `model` (palettes selects which).
 * `material_offset` 0 or a zero pairing offset means "no pairings" and returns
 * count 0. A malformed list fails by name. */
bool dq_nsbmd_material_pairings(const dq_nsbmd *bmd,
                                const dq_nsbmd_model *model, bool palettes,
                                dq_nsbmd_pairing *out, unsigned max,
                                unsigned *count, dq_nsbmd_error *error);

/* Index of the pairing covering `material`, or -1. */
int dq_nsbmd_pairing_for_material(const dq_nsbmd_pairing *pairings,
                                  unsigned count, unsigned material);

/* ── Render command list ───────────────────────────────────────────────
 *
 * nsbmd_docs, "RenderCommandList": a script of u8 opcode + u8 parameters, ended
 * by opcode 0x01. Bind Material (0x04, 0x24, 0x44) takes the material index and
 * Draw Mesh (0x05) takes the mesh index; a draw uses the material bound before
 * it. Parameter counts per opcode are the ones the document states, and an
 * opcode without a definite count (0x47, whose second parameter the document
 * marks with a question mark) fails by name rather than being skipped. */
#define DQ_NSBMD_MAX_DRAWS 64u

typedef struct dq_nsbmd_draw {
    uint8_t mesh;     /* index into the model's shapes/meshes */
    uint8_t material; /* index into the model's materials */
} dq_nsbmd_draw;

/* Where a refused command was found: the opcode byte and its offset from the
 * model's start. Filled only when the walk fails, so a real file's unsupported
 * opcode can be recorded as bytes rather than described vaguely. */
typedef struct dq_nsbmd_cmd_diagnostic {
    uint8_t opcode;
    uint64_t offset; /* from the model start */
} dq_nsbmd_cmd_diagnostic;

bool dq_nsbmd_draw_commands(const dq_nsbmd *bmd, const dq_nsbmd_model *model,
                            dq_nsbmd_draw *out, unsigned max, unsigned *count,
                            dq_nsbmd_cmd_diagnostic *diagnostic,
                            dq_nsbmd_error *error);

/* Parses `size` bytes at `data` into `out`. On failure `out` is zeroed and
 * `error` names the reason; on success `out` points into `data` and must not
 * outlive it. */
bool dq_nsbmd_parse(const uint8_t *data, size_t size, dq_nsbmd *out,
                    dq_nsbmd_error *error);

const char *dq_nsbmd_error_name(dq_nsbmd_error error);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_NSBMD_H */
