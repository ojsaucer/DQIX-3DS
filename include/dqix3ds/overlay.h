/* Overlay class model: which overlay id may occupy a class, and which id the
 * loader has actually recorded in it.
 *
 * Why this exists: overlay 30's replay leaves the bank at `0x0218B5A0`
 * because overlay ids 15-21 share that class base, and the replay must never
 * decide which overlay the game loaded from address containment alone
 * (TASKS.md CTR-073/CTR-077). This module is the data model for that
 * question, not a loader.
 *
 * Recorded facts it models (evidence in brackets):
 *
 *   - `func_020a1940` (`0x020A1940`) bounds its index below `0x23` (35),
 *     reads an 8-byte class entry from `0x020E8F20` per overlay id, keeps one
 *     loaded id per class at `0x01FFD364` (six slots of six bytes) and stores
 *     the id it just loaded with `strb r6,[r5,r1]` [CTR-077].
 *   - The class table maps overlay ids 22-30 all to slot 3 [CTR-077], and
 *     overlays 29 and 30 both carry `ram 0x021D8A40`, so class 3's load base
 *     is that address.
 *   - Overlay ids 15-21 share a class-4 base, `0x0218B5A0` [CTR-073]. The
 *     id that is *loaded* there is not recorded by any trace, so the model
 *     starts with no loaded id and only `dq_overlay_record_load` can set one.
 *   - The overlay table uses six distinct, 4-aligned load addresses inside
 *     main RAM: `0x021536e0`, `0x021842a0`, `0x0218b5a0`, `0x021d8a40`,
 *     `0x02200160`, `0x022a2180` [docs/re/OVERLAY_TABLE.md].
 *
 * The table and its class mapping are supplied by the caller
 * (`dq_overlay_model_set_table`); this module does not contain the game's
 * table. An id with no recorded class is a named refusal rather than a
 * guessed slot, and no function here reads a base to decide which overlay is
 * loaded. `dq_overlay_loaded_id` answers only from `dq_overlay_record_load`
 * calls, so a containment check can never be mistaken for trace evidence.
 *
 * Limits: this is a static table, not a trace. It does not parse the ROM
 * overlay table, decompress, DS-Protect-decrypt or run an `.init`/SInit
 * array (M2-104), and it does not claim which overlay the game loads.
 */
#ifndef DQIX3DS_OVERLAY_H
#define DQIX3DS_OVERLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ROM overlay table ids are exactly 0..34 (35 entries). */
#define DQ_OVERLAY_ID_COUNT 35u
/* 0x01FFD364: six class slots, each holding one loaded overlay id. */
#define DQ_OVERLAY_CLASS_COUNT 6u
/* Overlay load addresses are 4-aligned inside DS main RAM. */
#define DQ_OVERLAY_MAIN_RAM_BASE 0x02000000u
#define DQ_OVERLAY_MAIN_RAM_SIZE 0x00400000u
/* A valid id whose class was not recorded in the supplied table. */
#define DQ_OVERLAY_NO_CLASS 0xFFu

typedef enum dq_overlay_result {
    DQ_OVERLAY_OK = 0,
    /* No table has been set, so nothing can be answered yet. */
    DQ_OVERLAY_NO_TABLE,
    /* The id is outside 0..34, so the ROM table has no such overlay. */
    DQ_OVERLAY_UNKNOWN_ID,
    /* A valid id whose class entry was not recorded in the supplied table. */
    DQ_OVERLAY_UNRECORDED_ID,
    /* The class is outside 0..5. */
    DQ_OVERLAY_UNKNOWN_CLASS,
    /* The class is known, but no load has been recorded in it. */
    DQ_OVERLAY_NO_LOAD,
    /* Base not 4-aligned, outside main RAM, or duplicated. */
    DQ_OVERLAY_BAD_TABLE,
} dq_overlay_result;

/* Caller-supplied class table. `class_of[id]` is the class slot or
 * `DQ_OVERLAY_NO_CLASS` when this table does not record that id's class. */
typedef struct dq_overlay_table {
    uint32_t base[DQ_OVERLAY_CLASS_COUNT];
    uint8_t class_of[DQ_OVERLAY_ID_COUNT];
} dq_overlay_table;

/* Modelled state: the six loaded-id slots of 0x01FFD364 plus the table. */
typedef struct dq_overlay_model {
    dq_overlay_table table;
    /* Overlay id + 1; 0 means this class holds no recorded load. */
    uint8_t loaded[DQ_OVERLAY_CLASS_COUNT];
    bool ready;
} dq_overlay_model;

/* Stable names: "ok", "no-table", "unknown-id", "unrecorded-id",
 * "unknown-class", "no-load", "bad-table" (and "unknown" out of range). */
const char *dq_overlay_result_name(dq_overlay_result result);

/* Clears the table and every loaded slot. No overlay is assumed loaded. */
void dq_overlay_model_init(dq_overlay_model *model);

/* Validates and installs the class table, clearing the loaded slots: a class
 * table change is a new image, so old loads are not carried over. */
dq_overlay_result dq_overlay_model_set_table(dq_overlay_model *model,
                                            const dq_overlay_table *table);

/* The class slot for an overlay id: table lookup only, never a guess. */
dq_overlay_result dq_overlay_class_of(const dq_overlay_model *model,
                                     uint32_t overlay_id,
                                     uint32_t *class_index);

/* The class's recorded load base. This does not say which id is loaded. */
dq_overlay_result dq_overlay_base_of(const dq_overlay_model *model,
                                    uint32_t class_index, uint32_t *base);

/* Records that `overlay_id` was loaded into its class slot, as
 * `func_020a1940` does; a later id in the same class replaces it. */
dq_overlay_result dq_overlay_record_load(dq_overlay_model *model,
                                        uint32_t overlay_id,
                                        uint32_t *class_index);

/* Which id occupies the class, from recorded loads only; an empty class is
 * `DQ_OVERLAY_NO_LOAD`, never an inferred id. */
dq_overlay_result dq_overlay_loaded_id(const dq_overlay_model *model,
                                      uint32_t class_index,
                                      uint32_t *overlay_id);

#endif /* DQIX3DS_OVERLAY_H */
