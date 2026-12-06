/* Overlay class model tests.
 *
 * The fixture is the recorded data, not a guess: the six 4-aligned load
 * bases are the ROM overlay table's (docs/re/OVERLAY_TABLE.md), ids 22-30 are
 * class 3 with base 0x021D8A40 (both overlays 29 and 30 carry that base),
 * and ids 15-21 are class 4 with base 0x0218B5A0 (CTR-073). The class
 * assignment of the other four bases is fixture data: the dump records the
 * addresses but not which ids use them, so those ids stay unrecorded here
 * rather than being given an invented slot.
 */
#include "harness.h"

#include "dqix3ds/overlay.h"

#include <stdint.h>
#include <string.h>

static dq_overlay_table fixture_table(void) {
    dq_overlay_table table;
    memset(&table, 0, sizeof table);
    /* classes 0, 1, 2 and 5: recorded addresses, fixture assignment. */
    table.base[0] = 0x021536e0u;
    table.base[1] = 0x021842a0u;
    table.base[2] = 0x02200160u;
    /* class 3: the base both overlay 29 and overlay 30 carry. */
    table.base[3] = 0x021d8a40u;
    /* class 4: the class-4 base shared by overlays 15-21. */
    table.base[4] = 0x0218b5a0u;
    table.base[5] = 0x022a2180u;

    memset(table.class_of, DQ_OVERLAY_NO_CLASS, sizeof table.class_of);
    for (uint32_t id = 15u; id <= 21u; id++) {
        table.class_of[id] = 4u;
    }
    for (uint32_t id = 22u; id <= 30u; id++) {
        table.class_of[id] = 3u;
    }
    return table;
}

static void set_fixture(dq_overlay_model *model) {
    const dq_overlay_table table = fixture_table();
    CHECK_EQ_INT(dq_overlay_model_set_table(model, &table), DQ_OVERLAY_OK);
}

TEST_CASE(test_overlay_model_starts_empty) {
    dq_overlay_model model;
    dq_overlay_model_init(&model);

    uint32_t value = 0xFFFFFFFFu;
    /* Before a table is set nothing may be answered. */
    CHECK_EQ_INT(dq_overlay_class_of(&model, 29u, &value),
                 DQ_OVERLAY_NO_TABLE);
    CHECK_EQ_INT(dq_overlay_base_of(&model, 3u, &value), DQ_OVERLAY_NO_TABLE);
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 3u, &value),
                 DQ_OVERLAY_NO_TABLE);
    CHECK_EQ_INT(dq_overlay_record_load(&model, 29u, &value),
                 DQ_OVERLAY_NO_TABLE);

    set_fixture(&model);
    /* Every class slot starts with no recorded load, including class 4,
     * whose base is known but whose occupant is not. */
    for (uint32_t class_index = 0; class_index < DQ_OVERLAY_CLASS_COUNT;
         class_index++) {
        CHECK_EQ_INT(dq_overlay_loaded_id(&model, class_index, &value),
                     DQ_OVERLAY_NO_LOAD);
        CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_NO_LOAD), "no-load");
    }
}

TEST_CASE(test_overlay_table_validation) {
    dq_overlay_model model;
    dq_overlay_model_init(&model);
    dq_overlay_table table = fixture_table();
    uint32_t value = 0;

    /* Unaligned base. */
    table.base[0] = 0x021536e2u;
    CHECK_EQ_INT(dq_overlay_model_set_table(&model, &table),
                 DQ_OVERLAY_BAD_TABLE);
    /* Below main RAM. */
    table = fixture_table();
    table.base[0] = 0x01ff0000u;
    CHECK_EQ_INT(dq_overlay_model_set_table(&model, &table),
                 DQ_OVERLAY_BAD_TABLE);
    /* At the end of the window, so outside it. */
    table = fixture_table();
    table.base[5] = 0x02400000u;
    CHECK_EQ_INT(dq_overlay_model_set_table(&model, &table),
                 DQ_OVERLAY_BAD_TABLE);
    /* Two classes on one base would make a loaded id ambiguous. */
    table = fixture_table();
    table.base[0] = table.base[3];
    CHECK_EQ_INT(dq_overlay_model_set_table(&model, &table),
                 DQ_OVERLAY_BAD_TABLE);
    /* A class slot outside 0..5 is malformed, not an unknown class at
     * load time. */
    table = fixture_table();
    table.class_of[29] = 6u;
    CHECK_EQ_INT(dq_overlay_model_set_table(&model, &table),
                 DQ_OVERLAY_BAD_TABLE);
    /* An id marked unrecorded is valid table data. */
    table = fixture_table();
    table.class_of[0] = DQ_OVERLAY_NO_CLASS;
    CHECK_EQ_INT(dq_overlay_model_set_table(&model, &table), DQ_OVERLAY_OK);
    CHECK_EQ_INT(dq_overlay_class_of(&model, 0u, &value),
                 DQ_OVERLAY_UNRECORDED_ID);

    /* A refused table must not replace the one already installed. */
    CHECK_EQ_INT(dq_overlay_class_of(&model, 29u, &value), DQ_OVERLAY_OK);
    CHECK_EQ_INT(value, 3u);
}

TEST_CASE(test_overlay_recorded_mapping) {
    dq_overlay_model model;
    dq_overlay_model_init(&model);
    set_fixture(&model);
    uint32_t value = 0xFFFFFFFFu;

    for (uint32_t id = 22u; id <= 30u; id++) {
        CHECK_EQ_INT(dq_overlay_class_of(&model, id, &value), DQ_OVERLAY_OK);
        CHECK_EQ_INT(value, 3u);
        CHECK_EQ_INT(dq_overlay_base_of(&model, value, &value), DQ_OVERLAY_OK);
        CHECK_EQ_INT(value, 0x021d8a40u);
    }
    for (uint32_t id = 15u; id <= 21u; id++) {
        CHECK_EQ_INT(dq_overlay_class_of(&model, id, &value), DQ_OVERLAY_OK);
        CHECK_EQ_INT(value, 4u);
    }
    CHECK_EQ_INT(dq_overlay_base_of(&model, 4u, &value), DQ_OVERLAY_OK);
    CHECK_EQ_INT(value, 0x0218b5a0u);

    /* The dump does not record these ids' classes, so this table refuses
     * them by name instead of defaulting to a slot. */
    CHECK_EQ_INT(dq_overlay_class_of(&model, 0u, &value),
                 DQ_OVERLAY_UNRECORDED_ID);
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_UNRECORDED_ID),
                 "unrecorded-id");
    CHECK_EQ_INT(dq_overlay_class_of(&model, 21u, &value), DQ_OVERLAY_OK);
    CHECK_EQ_INT(dq_overlay_class_of(&model, 22u, &value), DQ_OVERLAY_OK);
    /* Out of the ROM table: a different refusal, not "unrecorded". */
    CHECK_EQ_INT(dq_overlay_class_of(&model, DQ_OVERLAY_ID_COUNT, &value),
                 DQ_OVERLAY_UNKNOWN_ID);
    CHECK_EQ_INT(dq_overlay_class_of(&model, 0xFFFFFFFFu, &value),
                 DQ_OVERLAY_UNKNOWN_ID);
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_UNKNOWN_ID),
                 "unknown-id");
}

TEST_CASE(test_overlay_load_records_one_id_per_class) {
    dq_overlay_model model;
    dq_overlay_model_init(&model);
    set_fixture(&model);
    uint32_t value = 0;
    uint32_t class_index = 0xFFFFFFFFu;

    CHECK_EQ_INT(dq_overlay_record_load(&model, 22u, &class_index),
                 DQ_OVERLAY_OK);
    CHECK_EQ_INT(class_index, 3u);
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 3u, &value), DQ_OVERLAY_OK);
    CHECK_EQ_INT(value, 22u);

    /* A later load in the same class replaces the recorded id, as the
     * loader's `strb` does. */
    CHECK_EQ_INT(dq_overlay_record_load(&model, 30u, &class_index),
                 DQ_OVERLAY_OK);
    CHECK_EQ_INT(class_index, 3u);
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 3u, &value), DQ_OVERLAY_OK);
    CHECK_EQ_INT(value, 30u);

    /* Class 4's base is known but its occupant is still unknown. */
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 4u, &value), DQ_OVERLAY_NO_LOAD);

    /* A refused load changes nothing. */
    CHECK_EQ_INT(dq_overlay_record_load(&model, DQ_OVERLAY_ID_COUNT, &value),
                 DQ_OVERLAY_UNKNOWN_ID);
    CHECK_EQ_INT(dq_overlay_record_load(&model, 0u, &value),
                 DQ_OVERLAY_UNRECORDED_ID);
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 3u, &value), DQ_OVERLAY_OK);
    CHECK_EQ_INT(value, 30u);

    CHECK_EQ_INT(dq_overlay_record_load(&model, 18u, &class_index),
                 DQ_OVERLAY_OK);
    CHECK_EQ_INT(class_index, 4u);
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 4u, &value), DQ_OVERLAY_OK);
    CHECK_EQ_INT(value, 18u);

    /* A new class table is a new image: old loads are not carried over. */
    dq_overlay_table table = fixture_table();
    CHECK_EQ_INT(dq_overlay_model_set_table(&model, &table), DQ_OVERLAY_OK);
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 3u, &value), DQ_OVERLAY_NO_LOAD);
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 4u, &value), DQ_OVERLAY_NO_LOAD);
}

TEST_CASE(test_overlay_class_bounds) {
    dq_overlay_model model;
    dq_overlay_model_init(&model);
    set_fixture(&model);
    uint32_t value = 0xFFFFFFFFu;

    CHECK_EQ_INT(dq_overlay_base_of(&model, DQ_OVERLAY_CLASS_COUNT, &value),
                 DQ_OVERLAY_UNKNOWN_CLASS);
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_UNKNOWN_CLASS),
                 "unknown-class");
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, DQ_OVERLAY_CLASS_COUNT,
                                      &value),
                 DQ_OVERLAY_UNKNOWN_CLASS);

    /* A load base is never accepted where a class slot is expected, so
     * address containment cannot answer which overlay is loaded. */
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 0x021d8a40u, &value),
                 DQ_OVERLAY_UNKNOWN_CLASS);
    CHECK_EQ_INT(dq_overlay_loaded_id(&model, 3u, &value),
                 DQ_OVERLAY_NO_LOAD);

    CHECK_EQ_INT(dq_overlay_base_of(&model, 0u, &value), DQ_OVERLAY_OK);
    CHECK_EQ_INT(value, 0x021536e0u);
    CHECK_EQ_INT(dq_overlay_base_of(&model, 5u, &value), DQ_OVERLAY_OK);
    CHECK_EQ_INT(value, 0x022a2180u);

    /* The six bases are the recorded set. */
    static const uint32_t bases[DQ_OVERLAY_CLASS_COUNT] = {
        0x021536e0u, 0x021842a0u, 0x0218b5a0u,
        0x021d8a40u, 0x02200160u, 0x022a2180u,
    };
    for (uint32_t class_index = 0; class_index < DQ_OVERLAY_CLASS_COUNT;
         class_index++) {
        CHECK_EQ_INT(dq_overlay_base_of(&model, class_index, &value),
                     DQ_OVERLAY_OK);
        bool found = false;
        for (uint32_t i = 0; i < DQ_OVERLAY_CLASS_COUNT; i++) {
            if (bases[i] == value) {
                found = true;
            }
        }
        CHECK(found);
    }
}

TEST_CASE(test_overlay_result_names) {
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_OK), "ok");
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_NO_TABLE), "no-table");
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_UNKNOWN_ID),
                 "unknown-id");
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_UNRECORDED_ID),
                 "unrecorded-id");
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_UNKNOWN_CLASS),
                 "unknown-class");
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_NO_LOAD), "no-load");
    CHECK_EQ_STR(dq_overlay_result_name(DQ_OVERLAY_BAD_TABLE), "bad-table");
    /* Out of the enum: a fixed name, not an out-of-bounds read. */
    CHECK_EQ_STR(dq_overlay_result_name((dq_overlay_result)99), "unknown");
}

void test_overlay_all(void);
void test_overlay_all(void) {
    test_overlay_model_starts_empty();
    test_overlay_table_validation();
    test_overlay_recorded_mapping();
    test_overlay_load_records_one_id_per_class();
    test_overlay_class_bounds();
    test_overlay_result_names();
}
