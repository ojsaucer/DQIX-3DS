#include "dqix3ds/overlay.h"

#include <string.h>

/* The six recorded bases are all 4-aligned and inside DS main RAM
 * (docs/re/OVERLAY_TABLE.md); a table that violates either invariant would
 * make the loaded-id slots point at a class that cannot exist. */
static bool base_ok(uint32_t base) {
    if ((base & 3u) != 0u) {
        return false;
    }
    if (base < DQ_OVERLAY_MAIN_RAM_BASE) {
        return false;
    }
    return base - DQ_OVERLAY_MAIN_RAM_BASE < DQ_OVERLAY_MAIN_RAM_SIZE;
}

const char *dq_overlay_result_name(dq_overlay_result result) {
    switch (result) {
    case DQ_OVERLAY_OK: return "ok";
    case DQ_OVERLAY_NO_TABLE: return "no-table";
    case DQ_OVERLAY_UNKNOWN_ID: return "unknown-id";
    case DQ_OVERLAY_UNRECORDED_ID: return "unrecorded-id";
    case DQ_OVERLAY_UNKNOWN_CLASS: return "unknown-class";
    case DQ_OVERLAY_NO_LOAD: return "no-load";
    case DQ_OVERLAY_BAD_TABLE: return "bad-table";
    }
    return "unknown";
}

void dq_overlay_model_init(dq_overlay_model *model) {
    if (model == NULL) {
        return;
    }
    memset(model, 0, sizeof *model);
    memset(model->table.class_of, DQ_OVERLAY_NO_CLASS,
           sizeof model->table.class_of);
}

dq_overlay_result dq_overlay_model_set_table(dq_overlay_model *model,
                                            const dq_overlay_table *table) {
    if (model == NULL || table == NULL) {
        return DQ_OVERLAY_BAD_TABLE;
    }
    for (uint32_t class_index = 0; class_index < DQ_OVERLAY_CLASS_COUNT;
         class_index++) {
        if (!base_ok(table->base[class_index])) {
            return DQ_OVERLAY_BAD_TABLE;
        }
        /* Six distinct load addresses: two classes sharing one would make a
         * loaded id ambiguous and would let containment pick a class. */
        for (uint32_t other = 0; other < class_index; other++) {
            if (table->base[other] == table->base[class_index]) {
                return DQ_OVERLAY_BAD_TABLE;
            }
        }
    }
    for (uint32_t overlay_id = 0; overlay_id < DQ_OVERLAY_ID_COUNT;
         overlay_id++) {
        const uint8_t class_index = table->class_of[overlay_id];
        if (class_index != DQ_OVERLAY_NO_CLASS
                && class_index >= DQ_OVERLAY_CLASS_COUNT) {
            return DQ_OVERLAY_BAD_TABLE;
        }
    }

    model->table = *table;
    /* A new image: no overlay has been recorded loaded yet. */
    memset(model->loaded, 0, sizeof model->loaded);
    model->ready = true;
    return DQ_OVERLAY_OK;
}

dq_overlay_result dq_overlay_class_of(const dq_overlay_model *model,
                                     uint32_t overlay_id,
                                     uint32_t *class_index) {
    if (model == NULL || class_index == NULL) {
        return DQ_OVERLAY_NO_TABLE;
    }
    if (!model->ready) {
        return DQ_OVERLAY_NO_TABLE;
    }
    if (overlay_id >= DQ_OVERLAY_ID_COUNT) {
        return DQ_OVERLAY_UNKNOWN_ID;
    }
    const uint8_t class_index_ = model->table.class_of[overlay_id];
    if (class_index_ == DQ_OVERLAY_NO_CLASS) {
        /* The supplied table does not record this id's class. A default
         * slot here would be a guess about the game's table. */
        return DQ_OVERLAY_UNRECORDED_ID;
    }
    *class_index = class_index_;
    return DQ_OVERLAY_OK;
}

dq_overlay_result dq_overlay_base_of(const dq_overlay_model *model,
                                    uint32_t class_index, uint32_t *base) {
    if (model == NULL || base == NULL) {
        return DQ_OVERLAY_NO_TABLE;
    }
    if (!model->ready) {
        return DQ_OVERLAY_NO_TABLE;
    }
    if (class_index >= DQ_OVERLAY_CLASS_COUNT) {
        return DQ_OVERLAY_UNKNOWN_CLASS;
    }
    *base = model->table.base[class_index];
    return DQ_OVERLAY_OK;
}

dq_overlay_result dq_overlay_record_load(dq_overlay_model *model,
                                        uint32_t overlay_id,
                                        uint32_t *class_index) {
    uint32_t class_index_ = 0;
    const dq_overlay_result result =
        dq_overlay_class_of(model, overlay_id, &class_index_);
    if (result != DQ_OVERLAY_OK) {
        return result;
    }
    /* func_020a1940 keeps one loaded id per class and stores it over the
     * previous one (`strb r6,[r5,r1]`), so a later load in the same class
     * replaces the recorded id. */
    model->loaded[class_index_] = (uint8_t)(overlay_id + 1u);
    if (class_index != NULL) {
        *class_index = class_index_;
    }
    return DQ_OVERLAY_OK;
}

dq_overlay_result dq_overlay_loaded_id(const dq_overlay_model *model,
                                      uint32_t class_index,
                                      uint32_t *overlay_id) {
    if (model == NULL || overlay_id == NULL) {
        return DQ_OVERLAY_NO_TABLE;
    }
    if (!model->ready) {
        return DQ_OVERLAY_NO_TABLE;
    }
    if (class_index >= DQ_OVERLAY_CLASS_COUNT) {
        return DQ_OVERLAY_UNKNOWN_CLASS;
    }
    const uint8_t loaded = model->loaded[class_index];
    if (loaded == 0u) {
        return DQ_OVERLAY_NO_LOAD;
    }
    *overlay_id = (uint32_t)loaded - 1u;
    return DQ_OVERLAY_OK;
}
