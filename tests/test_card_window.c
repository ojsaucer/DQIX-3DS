/* Card window: the ROM image the reset path's own DMA reads.
 *
 * Host twin of the console path: same module, same read semantics, memory source
 * here and a file source to prove the streaming branch. The refusal cases are the
 * ones that matter: a missing card, a write, and an address past the end must all
 * fail and be counted, because the guest polls a DMA enable bit for them.
 */
#include "harness.h"

#include "dqix3ds/card_window.h"
#include "dqix3ds/memory.h"

#include <stdio.h>
#include <string.h>

/* 0x40 bytes is enough to cover the header read at 0x08000080 with a small
 * margin, and small enough to check every byte of. */
static uint8_t s_image[0x40];
static uint8_t s_ram[0x1000];

static void fill_image(void) {
    for (unsigned i = 0; i < sizeof s_image; i++) {
        s_image[i] = (uint8_t)(0x40u + i);
    }
}

TEST_CASE(test_card_memory_source_reads) {
    fill_image();
    dq_card_window card;
    dq_card_window_init(&card);
    CHECK(!dq_card_window_present(&card));
    CHECK(!dq_card_window_attach_memory(&card, NULL, sizeof s_image));
    CHECK(!dq_card_window_attach_memory(&card, s_image, 0u));
    CHECK(dq_card_window_attach_memory(&card, s_image, sizeof s_image));
    CHECK(dq_card_window_present(&card));
    CHECK_EQ_INT(dq_card_window_size(&card), sizeof s_image);
    /* A second source is refused rather than silently shadowing the first. */
    CHECK(!dq_card_window_attach_memory(&card, s_image, sizeof s_image));

    /* The header read the reset path performs: 16-bit units from 0x08000080,
     * little-endian, unaligned 32-bit included. */
    uint32_t value = 0u;
    CHECK(dq_card_window_read(&card, DQ_CARD_BASE + 0x00u, 4u, &value));
    CHECK_EQ_INT(value, 0x43424140u);
    CHECK(dq_card_window_read(&card, DQ_CARD_BASE + 0x01u, 2u, &value));
    CHECK_EQ_INT(value, 0x4241u);
    CHECK(dq_card_window_read(&card, DQ_CARD_BASE + 0x3Fu, 1u, &value));
    CHECK_EQ_INT(value, 0x7Fu);

    /* Past the end and below the base are refusals, and they are counted. */
    const uint32_t before = card.refused;
    CHECK(!dq_card_window_read(&card, DQ_CARD_BASE + 0x40u, 1u, &value));
    CHECK(!dq_card_window_read(&card, DQ_CARD_BASE + 0x3Fu, 2u, &value));
    CHECK(!dq_card_window_read(&card, DQ_CARD_BASE - 2u, 2u, &value));
    CHECK(!dq_card_window_read(&card, DQ_CARD_BASE, 5u, &value));
    CHECK_EQ_INT(card.refused, before + 4u);
    CHECK(!dq_card_window_read(&card, DQ_CARD_BASE, 4u, NULL));
}

TEST_CASE(test_card_without_source_refuses) {
    dq_card_window card;
    dq_card_window_init(&card);
    uint32_t value = 0xDEADBEEFu;
    CHECK(!dq_card_window_read(&card, DQ_CARD_BASE + 0x80u, 2u, &value));
    CHECK_EQ_INT(value, 0xDEADBEEFu); /* a refusal leaves *out alone */
    CHECK_EQ_INT(card.refused, 1u);
    /* And a bus with no image attached stays unmapped rather than answering
     * zeroes, so the guest's DMA is refused by the bus itself. */
    dq_bus bus;
    CHECK(dq_bus_init(&bus, s_ram, sizeof s_ram, 0x02000000u));
    CHECK(!dq_card_window_attach_bus(&card, &bus));
}

TEST_CASE(test_card_bus_region) {
    fill_image();
    dq_card_window card;
    dq_card_window_init(&card);
    CHECK(dq_card_window_attach_memory(&card, s_image, sizeof s_image));
    dq_bus bus;
    CHECK(dq_bus_init(&bus, s_ram, sizeof s_ram, 0x02000000u));
    CHECK(dq_card_window_attach_bus(&card, &bus));

    uint32_t word = 0u;
    CHECK(dq_bus_read32(&bus, DQ_CARD_BASE + 0x00u, &word));
    CHECK_EQ_INT(word, 0x43424140u);
    uint16_t half = 0u;
    CHECK(dq_bus_read16(&bus, DQ_CARD_BASE + 0x02u, &half));
    CHECK_EQ_INT(half, 0x4342u);
    uint8_t byte = 0u;
    CHECK(dq_bus_read8(&bus, DQ_CARD_BASE + 0x3Fu, &byte));
    CHECK_EQ_INT(byte, 0x7Fu);
    /* The card is read-only: a write is refused by the bus, not stored. */
    const uint32_t faults = bus.fault_count;
    CHECK(!dq_bus_write8(&bus, DQ_CARD_BASE, 0x00u));
    CHECK_EQ_INT(bus.fault_count, faults + 1u);
    /* One byte past the image is outside the region: unmapped, not zero. */
    CHECK(!dq_bus_read8(&bus, DQ_CARD_BASE + 0x40u, &byte));
    dq_card_window_close(&card);
    CHECK(!dq_card_window_present(&card));
}

TEST_CASE(test_card_file_source) {
    static const char *path = "build/host/card-window-test.bin";
    fill_image();
    FILE *out = fopen(path, "wb");
    CHECK(out != NULL);
    if (out == NULL) {
        return;
    }
    CHECK_EQ_INT(fwrite(s_image, 1u, sizeof s_image, out), sizeof s_image);
    CHECK_EQ_INT(fclose(out), 0);

    dq_card_window card;
    dq_card_window_init(&card);
    size_t size = 0u;
    CHECK(!dq_card_window_open(&card, "build/host/definitely-missing.bin",
                               &size));
    CHECK(dq_card_window_open(&card, path, &size));
    CHECK_EQ_INT(size, sizeof s_image);
    CHECK(dq_card_window_present(&card));

    uint32_t value = 0u;
    CHECK(dq_card_window_read(&card, DQ_CARD_BASE + 0x02u, 2u, &value));
    CHECK_EQ_INT(value, 0x4342u);
    CHECK(dq_card_window_read(&card, DQ_CARD_BASE + 0x20u, 4u, &value));
    CHECK_EQ_INT(value, 0x63626160u);
    /* Reading past the end of a file-backed image refuses the same way. */
    CHECK(!dq_card_window_read(&card, DQ_CARD_BASE + 0x40u, 1u, &value));
    dq_card_window_close(&card);
    CHECK(!dq_card_window_present(&card));
    CHECK_EQ_INT(remove(path), 0);
}

void test_card_window_all(void);
void test_card_window_all(void) {
    test_card_memory_source_reads();
    test_card_without_source_refuses();
    test_card_bus_region();
    test_card_file_source();
}
