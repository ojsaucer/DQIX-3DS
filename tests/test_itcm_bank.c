#include "harness.h"

#include "dqix3ds/game_runtime.h"
#include "dqix3ds/itcm_bank.h"
#include "dqix3ds/memory.h"
#include "dqix3ds/sha1.h"

#include <string.h>

/* The recorded ITCM record: 0x1740 code, 0x5B40 BSS, inside 32 KiB. */
TEST_CASE(test_itcm_bank_record_is_pinned) {
    CHECK_EQ_INT(DQ_ITCM_BANK_CODE_SIZE, 0x1740);
    CHECK_EQ_INT(DQ_ITCM_BANK_BSS_SIZE, 0x5B40);
    CHECK(DQ_ITCM_BANK_CODE_SIZE + DQ_ITCM_BANK_BSS_SIZE <=
          DQ_GAME_ITCM_SIZE);
    CHECK(strcmp(DQ_ITCM_BANK_SHA1,
                 "d76b5a10d7768f41072b041efecfd205e5df96e2") == 0);
}

static void synth_bank(uint8_t *bank, size_t size) {
    /* A synthetic bank, never game bytes: a tiny ARM program that adds and
     * returns, then a counted pattern so every byte is exercised. */
    static const uint32_t words[] = {0xE2800001u, 0xE12FFF1Eu};
    memset(bank, 0, size);
    for (unsigned i = 0; i < (unsigned)(sizeof words / sizeof words[0]); i++) {
        bank[i * 4u + 0u] = (uint8_t)(words[i] & 0xFFu);
        bank[i * 4u + 1u] = (uint8_t)((words[i] >> 8) & 0xFFu);
        bank[i * 4u + 2u] = (uint8_t)((words[i] >> 16) & 0xFFu);
        bank[i * 4u + 3u] = (uint8_t)((words[i] >> 24) & 0xFFu);
    }
    for (size_t i = 8; i < size; i++) {
        bank[i] = (uint8_t)(i * 7u);
    }
}

static void hex_of(const uint8_t *data, size_t size, char out[41]) {
    uint8_t digest[20];
    static const char hex[] = "0123456789abcdef";
    dq_sha1(data, size, digest);
    for (unsigned i = 0; i < 20; i++) {
        out[i * 2] = hex[(digest[i] >> 4) & 0xFu];
        out[i * 2 + 1] = hex[digest[i] & 0xFu];
    }
    out[40] = '\0';
}

TEST_CASE(test_itcm_bank_identity_is_a_fingerprint) {
    uint8_t bank[DQ_ITCM_BANK_CODE_SIZE];
    synth_bank(bank, sizeof bank);
    char hex[41];
    hex_of(bank, sizeof bank, hex);
    CHECK(dq_itcm_bank_identity(bank, sizeof bank, hex));
    /* The recorded constant is a different bank, so it is a mismatch. */
    CHECK(!dq_itcm_bank_identity(bank, sizeof bank, DQ_ITCM_BANK_SHA1));
    CHECK(!dq_itcm_bank_identity(NULL, sizeof bank, hex));
    CHECK(!dq_itcm_bank_identity(bank, 0u, hex));
    CHECK(!dq_itcm_bank_identity(bank, sizeof bank, NULL));
    /* A shorter string, or the same digest in uppercase, is malformed. */
    CHECK(!dq_itcm_bank_identity(bank, sizeof bank, "abcdef"));
    char upper[41];
    memcpy(upper, hex, sizeof upper);
    for (unsigned i = 0; i < 40; i++) {
        if (upper[i] >= 'a' && upper[i] <= 'f') {
            upper[i] = (char)(upper[i] - 'a' + 'A');
        }
    }
    CHECK(!dq_itcm_bank_identity(bank, sizeof bank, upper));
}

typedef struct {
    uint8_t ram[0x100];
    uint8_t itcm[0x8000];
    dq_bus bus;
} itcm_bank_fixture;

static void with_itcm_window(itcm_bank_fixture *fixture) {
    CHECK(dq_bus_init(&fixture->bus, fixture->ram, sizeof fixture->ram,
                      0x02000000u));
    CHECK(dq_bus_attach_ram_window(&fixture->bus, fixture->itcm,
                                   sizeof fixture->itcm, DQ_GAME_ITCM_BASE));
}

TEST_CASE(test_itcm_bank_places_a_bank_and_zeroes_the_bss) {
    itcm_bank_fixture fixture;
    memset(&fixture, 0, sizeof fixture);
    with_itcm_window(&fixture);
    /* A previous bank's BSS is already there; placement must clear it. */
    CHECK(dq_bus_write8(&fixture.bus,
                        DQ_GAME_ITCM_BASE + DQ_ITCM_BANK_CODE_SIZE, 0xAAu));

    uint8_t bank[DQ_ITCM_BANK_CODE_SIZE];
    synth_bank(bank, sizeof bank);
    CHECK_EQ_INT(dq_itcm_bank_place(&fixture.bus, bank, sizeof bank),
                 DQ_ITCM_BANK_OK);

    /* The code lands byte for byte at the ITCM base. */
    for (size_t i = 0; i < sizeof bank; i++) {
        uint8_t byte = 0;
        CHECK(dq_bus_read8(&fixture.bus, DQ_GAME_ITCM_BASE + (uint32_t)i,
                           &byte));
        CHECK_EQ_INT(byte, bank[i]);
    }
    /* The BSS after it is zeroed, and the byte past it is untouched. */
    uint8_t byte = 0xFF;
    CHECK(dq_bus_read8(&fixture.bus,
                       DQ_GAME_ITCM_BASE + DQ_ITCM_BANK_CODE_SIZE, &byte));
    CHECK_EQ_INT(byte, 0);
    CHECK(dq_bus_read8(&fixture.bus,
                       DQ_GAME_ITCM_BASE + DQ_ITCM_BANK_BSS_SIZE, &byte));
    CHECK_EQ_INT(byte, 0);
    /* Main RAM is never touched by the placement. */
    for (size_t i = 0; i < sizeof fixture.ram; i++) {
        CHECK_EQ_INT(fixture.ram[i], 0);
    }
}

TEST_CASE(test_itcm_bank_refuses_a_bank_of_the_wrong_shape) {
    itcm_bank_fixture fixture;
    memset(&fixture, 0, sizeof fixture);
    with_itcm_window(&fixture);
    uint8_t small[0x1000];
    memset(small, 0x5A, sizeof small);
    CHECK_EQ_INT(dq_itcm_bank_place(&fixture.bus, small, sizeof small),
                 DQ_ITCM_BANK_WRONG_SIZE);
    /* Larger than the ITCM window: named as oversized, not truncated. */
    uint8_t big[DQ_GAME_ITCM_SIZE + 4u];
    memset(big, 0x5A, sizeof big);
    CHECK_EQ_INT(dq_itcm_bank_place(&fixture.bus, big, sizeof big),
                 DQ_ITCM_BANK_OVERSIZED);
    CHECK_EQ_INT(dq_itcm_bank_place(&fixture.bus, small, 0u),
                 DQ_ITCM_BANK_EMPTY);
    CHECK_EQ_INT(dq_itcm_bank_place(&fixture.bus, NULL, sizeof small),
                 DQ_ITCM_BANK_NO_BANK);
    CHECK_EQ_INT(dq_itcm_bank_place(NULL, small, sizeof small),
                 DQ_ITCM_BANK_NO_BUS);
    /* Nothing was written by any refusal. */
    for (size_t i = 0; i < sizeof fixture.itcm; i++) {
        CHECK_EQ_INT(fixture.itcm[i], 0);
    }

    /* Without the ITCM window the bus refuses by name. */
    uint8_t ram[0x40];
    dq_bus plain;
    CHECK(dq_bus_init(&plain, ram, sizeof ram, 0x02000000u));
    uint8_t bank[DQ_ITCM_BANK_CODE_SIZE];
    synth_bank(bank, sizeof bank);
    CHECK_EQ_INT(dq_itcm_bank_place(&plain, bank, sizeof bank),
                 DQ_ITCM_BANK_WINDOW_MISSING);
    /* A window too small for the code and BSS is also a named refusal. */
    uint8_t tiny_window[0x1000];
    dq_bus tiny;
    CHECK(dq_bus_init(&tiny, ram, sizeof ram, 0x02000000u));
    CHECK(dq_bus_attach_ram_window(&tiny, tiny_window, sizeof tiny_window,
                                   DQ_GAME_ITCM_BASE));
    CHECK_EQ_INT(dq_itcm_bank_place(&tiny, bank, sizeof bank),
                 DQ_ITCM_BANK_WINDOW_MISSING);
}

TEST_CASE(test_itcm_bank_verified_refuses_a_foreign_bank) {
    itcm_bank_fixture fixture;
    memset(&fixture, 0, sizeof fixture);
    with_itcm_window(&fixture);
    uint8_t bank[DQ_ITCM_BANK_CODE_SIZE];
    synth_bank(bank, sizeof bank);
    CHECK_EQ_INT(dq_itcm_bank_place_verified(&fixture.bus, bank,
                                             sizeof bank),
                 DQ_ITCM_BANK_IDENTITY_MISMATCH);
    /* A refused bank leaves the window exactly as it was. */
    for (size_t i = 0; i < sizeof fixture.itcm; i++) {
        CHECK_EQ_INT(fixture.itcm[i], 0);
    }
    CHECK_EQ_INT(dq_itcm_bank_place_verified(NULL, bank, sizeof bank),
                 DQ_ITCM_BANK_NO_BUS);
    CHECK_EQ_INT(dq_itcm_bank_place_verified(&fixture.bus, NULL,
                                             sizeof bank),
                 DQ_ITCM_BANK_NO_BANK);
    CHECK_EQ_INT(dq_itcm_bank_place_verified(&fixture.bus, bank, 0u),
                 DQ_ITCM_BANK_EMPTY);
}

TEST_CASE(test_itcm_bank_status_names_are_named) {
    CHECK(strcmp(dq_itcm_bank_status_name(DQ_ITCM_BANK_OK), "ok") == 0);
    CHECK(strcmp(dq_itcm_bank_status_name(DQ_ITCM_BANK_NO_BUS), "no-bus") ==
          0);
    CHECK(strcmp(dq_itcm_bank_status_name(DQ_ITCM_BANK_OVERSIZED),
                 "bank-oversized") == 0);
    CHECK(strcmp(dq_itcm_bank_status_name(DQ_ITCM_BANK_WINDOW_MISSING),
                 "window-missing") == 0);
    CHECK(strcmp(dq_itcm_bank_status_name(DQ_ITCM_BANK_IDENTITY_MISMATCH),
                 "identity-mismatch") == 0);
}

void test_itcm_bank_all(void) {
    test_itcm_bank_record_is_pinned();
    test_itcm_bank_identity_is_a_fingerprint();
    test_itcm_bank_places_a_bank_and_zeroes_the_bss();
    test_itcm_bank_refuses_a_bank_of_the_wrong_shape();
    test_itcm_bank_verified_refuses_a_foreign_bank();
    test_itcm_bank_status_names_are_named();
}
