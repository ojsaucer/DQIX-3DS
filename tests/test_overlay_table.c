/* Overlay table parser tests.
 *
 * The fixture is synthetic table bytes, not the owner's dump: it reproduces
 * the invariants docs/re/OVERLAY_TABLE.md records (35 records of 32 bytes,
 * ids 0..34, six distinct 4-aligned bases, the compressed flag and a stored
 * extent smaller than ram_size, an SInit range inside the image, and the
 * overlay-29 DS-Protect record from dsd's log). No overlay bytes are
 * included, and nothing here claims which overlay the game loads.
 */
#include "harness.h"

#include "dqix3ds/overlay_table.h"

#include <stdint.h>
#include <string.h>

static void put_u32(uint8_t *bytes, size_t offset, uint32_t value) {
    bytes[offset + 0] = (uint8_t)(value & 0xFFu);
    bytes[offset + 1] = (uint8_t)((value >> 8) & 0xFFu);
    bytes[offset + 2] = (uint8_t)((value >> 16) & 0xFFu);
    bytes[offset + 3] = (uint8_t)((value >> 24) & 0xFFu);
}

/* Four of the six recorded bases; the other two are below. */
static const uint32_t OTHER_BASES[4] = {
    0x021536e0u, 0x021842a0u, 0x02200160u, 0x022a2180u,
};

static uint32_t fixture_base(unsigned index) {
    if (index >= 15u && index <= 21u) {
        return 0x0218b5a0u; /* class 4 */
    }
    if (index >= 22u && index <= 30u) {
        return 0x021d8a40u; /* class 3, shared by overlays 29 and 30 */
    }
    return OTHER_BASES[index % 4u];
}

static void put_entry(uint8_t *bytes, unsigned index, uint32_t ram_size,
                      uint32_t stored, bool compressed) {
    const size_t at = (size_t)index * DQ_OVL_ENTRY_SIZE;
    const uint32_t base = fixture_base(index);
    put_u32(bytes, at + 0, index);
    put_u32(bytes, at + 4, base);
    put_u32(bytes, at + 8, ram_size);
    put_u32(bytes, at + 12, 0x100u);
    put_u32(bytes, at + 16, base + 0x10u);
    put_u32(bytes, at + 20, base + 0x14u);
    put_u32(bytes, at + 24, index);
    put_u32(bytes, at + 28,
            (compressed ? DQ_OVL_COMPRESSED_BIT : 0u) | stored);
}

/* 0 uncompressed and 29 uncompressed on purpose; the rest compressed with
 * half their image stored, as the recorded extents are smaller. */
static void fixture(uint8_t *bytes) {
    memset(bytes, 0, DQ_OVL_TABLE_SIZE);
    for (unsigned index = 0; index < DQ_OVL_COUNT; index++) {
        const uint32_t ram_size = 0x400u + index * 0x10u;
        const bool raw = index == 0u || index == DQ_OVL_PROTECTED_ID;
        put_entry(bytes, index, ram_size, raw ? ram_size : ram_size / 2u,
                  !raw);
    }
}

TEST_CASE(test_ovl_table_parse) {
    uint8_t bytes[DQ_OVL_TABLE_SIZE];
    fixture(bytes);
    dq_ovl_table table;
    memset(&table, 0xAA, sizeof table);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_OK);
    CHECK_EQ_INT(table.count, DQ_OVL_COUNT);

    /* Six distinct bases, and ids 22..30 share the class-3 base. */
    uint32_t seen[6];
    unsigned distinct = 0;
    for (unsigned index = 0; index < DQ_OVL_COUNT; index++) {
        const uint32_t base = table.entries[index].ram_address;
        bool known = false;
        for (unsigned i = 0; i < distinct; i++) {
            if (seen[i] == base) {
                known = true;
            }
        }
        if (!known) {
            CHECK(distinct < 6u);
            seen[distinct++] = base;
        }
        CHECK_EQ_INT(table.entries[index].id, index);
        if (index >= 22u && index <= 30u) {
            CHECK_EQ_INT(base, 0x021d8a40u);
        }
    }
    CHECK_EQ_INT(distinct, 6u);

    for (unsigned index = 0; index < DQ_OVL_COUNT; index++) {
        const dq_ovl_entry *entry = dq_ovl_find(&table, index);
        CHECK(entry != NULL);
        const bool raw = index == 0u || index == DQ_OVL_PROTECTED_ID;
        CHECK_EQ_STR(dq_ovl_encoding_name(dq_ovl_encoding_of(entry)),
                     raw ? "raw" : "blz");
        const uint32_t stored = entry->flags & DQ_OVL_STORED_MASK;
        CHECK_EQ_INT(stored, raw ? entry->ram_size : entry->ram_size / 2u);
        if (!raw) {
            /* The recorded extents are smaller than the image. */
            CHECK(stored < entry->ram_size);
        }
    }

    CHECK(dq_ovl_find(&table, DQ_OVL_COUNT) == NULL);
    CHECK(dq_ovl_find(&table, 0xFFFFFFFFu) == NULL);
    dq_ovl_table empty;
    memset(&empty, 0, sizeof empty);
    CHECK(dq_ovl_find(&empty, 0u) == NULL);
    CHECK_EQ_INT(dq_ovl_parse(NULL, DQ_OVL_TABLE_SIZE, &table), DQ_OVL_NULL);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, NULL), DQ_OVL_NULL);
}

TEST_CASE(test_ovl_table_encoding_and_protection) {
    uint8_t bytes[DQ_OVL_TABLE_SIZE];
    fixture(bytes);
    dq_ovl_table table;
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_OK);

    CHECK_EQ_STR(dq_ovl_encoding_name(DQ_OVL_ENCODING_RAW), "raw");
    CHECK_EQ_STR(dq_ovl_encoding_name(DQ_OVL_ENCODING_BLZ), "blz");
    CHECK_EQ_STR(dq_ovl_encoding_name((dq_ovl_encoding)99), "unknown");
    CHECK_EQ_STR(dq_ovl_protection_name(DQ_OVL_PROTECTION_NONE), "none");
    CHECK_EQ_STR(dq_ovl_protection_name(DQ_OVL_PROTECTION_DS_PROTECT),
                 "ds-protect");
    CHECK_EQ_STR(dq_ovl_protection_name((dq_ovl_protection)99), "unknown");
    CHECK_EQ_STR(dq_ovl_decode_result_name(DQ_OVL_DECODE_OK), "ok");
    CHECK_EQ_STR(dq_ovl_decode_result_name(DQ_OVL_DECODE_NULL), "null");
    CHECK_EQ_STR(dq_ovl_decode_result_name(DQ_OVL_DECODE_TOO_SMALL),
                 "too-small");
    CHECK_EQ_STR(dq_ovl_decode_result_name(DQ_OVL_DECODE_UNSUPPORTED),
                 "unsupported");

    /* Only overlay 29 is in dsd's recorded decryption; the table itself
     * does not say, so no other id is claimed. */
    CHECK_EQ_INT(dq_ovl_protection_of(DQ_OVL_PROTECTED_ID),
                 DQ_OVL_PROTECTION_DS_PROTECT);
    CHECK_EQ_INT(dq_ovl_protection_of(0u), DQ_OVL_PROTECTION_NONE);
    CHECK(!dq_ovl_decrypt_supported());

    /* A raw entry is copied; a compressed one and the protected one are
     * named refusals, not guesses. */
    uint8_t image[0x600];
    memset(image, 0x5A, sizeof image);
    uint8_t out[0x600];
    const dq_ovl_entry *raw = dq_ovl_find(&table, 0u);
    CHECK_EQ_INT(dq_ovl_decode(raw, image, sizeof image, out, sizeof out),
                 DQ_OVL_DECODE_OK);
    CHECK_EQ_INT(out[0], 0x5A);
    CHECK_EQ_INT(out[raw->ram_size - 1u], 0x5A);
    CHECK_EQ_INT(dq_ovl_decode(raw, image, sizeof image, out,
                               raw->ram_size - 1u),
                 DQ_OVL_DECODE_TOO_SMALL);

    const dq_ovl_entry *blz = dq_ovl_find(&table, 30u);
    CHECK_EQ_INT(dq_ovl_decode(blz, image, sizeof image, out, sizeof out),
                 DQ_OVL_DECODE_UNSUPPORTED);
    const dq_ovl_entry *protected = dq_ovl_find(&table, DQ_OVL_PROTECTED_ID);
    CHECK_EQ_INT(dq_ovl_decode(protected, image, sizeof image, out,
                               sizeof out),
                 DQ_OVL_DECODE_UNSUPPORTED);
    CHECK_EQ_INT(dq_ovl_decode(NULL, image, sizeof image, out, sizeof out),
                 DQ_OVL_DECODE_NULL);
    CHECK_EQ_INT(dq_ovl_decode(raw, NULL, sizeof image, out, sizeof out),
                 DQ_OVL_DECODE_NULL);
}

TEST_CASE(test_ovl_table_refusals) {
    uint8_t bytes[DQ_OVL_TABLE_SIZE];
    dq_ovl_table table;
    fixture(bytes);

    /* Not one 35-entry table. */
    CHECK_EQ_INT(dq_ovl_parse(bytes, DQ_OVL_TABLE_SIZE - 1u, &table),
                 DQ_OVL_SIZE);
    CHECK_EQ_INT(dq_ovl_parse(bytes, DQ_OVL_TABLE_SIZE + 1u, &table),
                 DQ_OVL_SIZE);

    /* A record's id differs from its index. */
    put_entry(bytes, 5, 0x450u, 0x225u, true);
    put_u32(bytes, 5u * DQ_OVL_ENTRY_SIZE, 6u);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_ID_ORDER);

    /* An undefined flag bit. */
    fixture(bytes);
    put_u32(bytes, 7u * DQ_OVL_ENTRY_SIZE + 28, 0x02000000u | 0x220u);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table),
                 DQ_OVL_RESERVED_FLAGS);

    /* No loadable code. */
    fixture(bytes);
    put_entry(bytes, 9, 0u, 0u, true);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_EMPTY_RAM);

    /* Unaligned, below main RAM, and overrunning its end. */
    fixture(bytes);
    put_u32(bytes, 3u * DQ_OVL_ENTRY_SIZE + 4, 0x021536e2u);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_BAD_LOAD);
    fixture(bytes);
    put_u32(bytes, 3u * DQ_OVL_ENTRY_SIZE + 4, 0x01ff0000u);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_BAD_LOAD);
    fixture(bytes);
    put_entry(bytes, 4, DQ_OVL_MAIN_RAM_SIZE, DQ_OVL_MAIN_RAM_SIZE / 2u, true);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_BAD_LOAD);

    /* A file id outside the table. */
    fixture(bytes);
    put_u32(bytes, 11u * DQ_OVL_ENTRY_SIZE + 24, DQ_OVL_COUNT);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_BAD_FILE);

    /* Stored extent incompatible with the compressed flag. */
    fixture(bytes);
    put_entry(bytes, 6, 0x460u, 0x460u, true);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table),
                 DQ_OVL_STORED_SIZE);
    fixture(bytes);
    put_entry(bytes, 6, 0x460u, 0x45Fu, false);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table),
                 DQ_OVL_STORED_SIZE);
    fixture(bytes);
    put_entry(bytes, 6, 0x460u, 0u, true);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table),
                 DQ_OVL_STORED_SIZE);

    /* SInit half-empty, reversed, misaligned, and outside the image. */
    fixture(bytes);
    put_u32(bytes, 8u * DQ_OVL_ENTRY_SIZE + 16, 0u);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_BAD_SINIT);
    fixture(bytes);
    {
        const uint32_t base = fixture_base(8u);
        put_u32(bytes, 8u * DQ_OVL_ENTRY_SIZE + 16, base + 0x14u);
        put_u32(bytes, 8u * DQ_OVL_ENTRY_SIZE + 20, base + 0x10u);
    }
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_BAD_SINIT);
    fixture(bytes);
    put_u32(bytes, 8u * DQ_OVL_ENTRY_SIZE + 16, fixture_base(8u) + 0x11u);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_BAD_SINIT);
    fixture(bytes);
    put_u32(bytes, 8u * DQ_OVL_ENTRY_SIZE + 20,
            fixture_base(8u) + 0x400u + 8u * 0x10u + 4u);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_BAD_SINIT);

    /* A refused parse leaves nothing behind; the next valid one works. */
    CHECK_EQ_INT(table.count, 0u);
    fixture(bytes);
    CHECK_EQ_INT(dq_ovl_parse(bytes, sizeof bytes, &table), DQ_OVL_OK);
    CHECK_EQ_INT(table.count, DQ_OVL_COUNT);
}

TEST_CASE(test_ovl_result_names) {
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_OK), "ok");
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_NULL), "null");
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_SIZE), "size");
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_ID_ORDER), "id-order");
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_RESERVED_FLAGS),
                 "reserved-flags");
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_EMPTY_RAM), "empty-ram");
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_BAD_LOAD), "bad-load");
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_BAD_FILE), "bad-file");
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_STORED_SIZE), "stored-size");
    CHECK_EQ_STR(dq_ovl_result_name(DQ_OVL_BAD_SINIT), "bad-sinit");
    CHECK_EQ_STR(dq_ovl_result_name((dq_ovl_result)99), "unknown");
}

void test_overlay_table_all(void);
void test_overlay_table_all(void) {
    test_ovl_table_parse();
    test_ovl_table_encoding_and_protection();
    test_ovl_table_refusals();
    test_ovl_result_names();
}
