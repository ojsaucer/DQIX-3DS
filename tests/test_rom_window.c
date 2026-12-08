/* Read-only image windows: the card image and the ARM9 BIOS.
 *
 * Host twin of the console path: same module, same read semantics, memory source
 * here and a file source to prove the streaming branch. The refusal cases are the
 * ones that matter: a missing image, a write, and an address past the end must
 * all fail and be counted, because the guest polls a DMA enable bit for them.
 */
#include "harness.h"

#include "dqix3ds/memory.h"
#include "dqix3ds/rom_window.h"

#include <stdio.h>
#include <string.h>

static uint8_t s_image[0x40];
static uint8_t s_ram[0x1000];

static void fill_image(void) {
    for (unsigned i = 0; i < sizeof s_image; i++) {
        s_image[i] = (uint8_t)(0x40u + i);
    }
}

TEST_CASE(test_rom_memory_source_reads) {
    fill_image();
    dq_rom_window window;
    dq_rom_window_init(&window);
    CHECK(!dq_rom_window_present(&window));
    CHECK(!dq_rom_window_attach_memory(&window, DQ_ROM_CARD_BASE, NULL,
                                       sizeof s_image));
    CHECK(!dq_rom_window_attach_memory(&window, DQ_ROM_CARD_BASE, s_image, 0u));
    /* A window that would run past the end of the address space is refused, not
     * truncated. (Ending exactly at 2^32 is fine and is not tested here.) */
    CHECK(!dq_rom_window_attach_memory(&window, 0xFFFFFFF0u, s_image, 0x40u));
    CHECK(dq_rom_window_attach_memory(&window, DQ_ROM_CARD_BASE, s_image,
                                      sizeof s_image));
    CHECK(dq_rom_window_present(&window));
    CHECK_EQ_INT(dq_rom_window_base(&window), DQ_ROM_CARD_BASE);
    CHECK_EQ_INT(dq_rom_window_size(&window), sizeof s_image);
    /* A second source is refused rather than silently shadowing the first. */
    CHECK(!dq_rom_window_attach_memory(&window, DQ_ROM_CARD_BASE, s_image,
                                       sizeof s_image));

    /* The header read the reset path performs: little-endian, unaligned
     * included. */
    uint32_t value = 0u;
    CHECK(dq_rom_window_read(&window, DQ_ROM_CARD_BASE + 0x00u, 4u, &value));
    CHECK_EQ_INT(value, 0x43424140u);
    CHECK(dq_rom_window_read(&window, DQ_ROM_CARD_BASE + 0x01u, 2u, &value));
    CHECK_EQ_INT(value, 0x4241u);
    CHECK(dq_rom_window_read(&window, DQ_ROM_CARD_BASE + 0x3Fu, 1u, &value));
    CHECK_EQ_INT(value, 0x7Fu);

    /* Past the end and below the base are refusals, and they are counted. */
    const uint32_t before = window.refused;
    CHECK(!dq_rom_window_read(&window, DQ_ROM_CARD_BASE + 0x40u, 1u, &value));
    CHECK(!dq_rom_window_read(&window, DQ_ROM_CARD_BASE + 0x3Fu, 2u, &value));
    CHECK(!dq_rom_window_read(&window, DQ_ROM_CARD_BASE - 2u, 2u, &value));
    CHECK(!dq_rom_window_read(&window, DQ_ROM_CARD_BASE, 5u, &value));
    CHECK_EQ_INT(window.refused, before + 4u);
    CHECK(!dq_rom_window_read(&window, DQ_ROM_CARD_BASE, 4u, NULL));
}

TEST_CASE(test_rom_without_source_refuses) {
    dq_rom_window window;
    dq_rom_window_init(&window);
    uint32_t value = 0xDEADBEEFu;
    CHECK(!dq_rom_window_read(&window, DQ_ROM_CARD_BASE + 0x80u, 2u, &value));
    CHECK_EQ_INT(value, 0xDEADBEEFu); /* a refusal leaves *out alone */
    CHECK_EQ_INT(window.refused, 1u);
    /* And a bus with no image attached stays unmapped rather than answering
     * zeroes, so the guest's DMA is refused by the bus itself. */
    dq_bus bus;
    CHECK(dq_bus_init(&bus, s_ram, sizeof s_ram, 0x02000000u));
    CHECK(!dq_rom_window_attach_bus(&window, &bus));
}

TEST_CASE(test_rom_bios9_base) {
    /* The BIOS window is the same type at a different base: the reset path's
     * read at 0xFFFF0020 must resolve there and nowhere else (CTR-207). */
    fill_image();
    dq_rom_window bios;
    dq_rom_window_init(&bios);
    CHECK(dq_rom_window_attach_memory(&bios, DQ_ROM_BIOS9_BASE, s_image,
                                      sizeof s_image));
    uint32_t value = 0u;
    CHECK(dq_rom_window_read(&bios, DQ_ROM_BIOS9_BASE + 0x20u, 4u, &value));
    CHECK_EQ_INT(value, 0x63626160u);
    /* The card base is not this window: the same offset there is refused. */
    CHECK(!dq_rom_window_read(&bios, DQ_ROM_CARD_BASE + 0x20u, 4u, &value));

    dq_bus bus;
    CHECK(dq_bus_init(&bus, s_ram, sizeof s_ram, 0x02000000u));
    CHECK(dq_rom_window_attach_bus(&bios, &bus));
    CHECK(dq_bus_read32(&bus, DQ_ROM_BIOS9_BASE + 0x20u, &value));
    CHECK_EQ_INT(value, 0x63626160u);
    CHECK(!dq_bus_read32(&bus, DQ_ROM_CARD_BASE + 0x20u, &value));
}

TEST_CASE(test_rom_bus_region) {
    fill_image();
    dq_rom_window window;
    dq_rom_window_init(&window);
    CHECK(dq_rom_window_attach_memory(&window, DQ_ROM_CARD_BASE, s_image,
                                      sizeof s_image));
    dq_bus bus;
    CHECK(dq_bus_init(&bus, s_ram, sizeof s_ram, 0x02000000u));
    CHECK(dq_rom_window_attach_bus(&window, &bus));

    uint32_t word = 0u;
    CHECK(dq_bus_read32(&bus, DQ_ROM_CARD_BASE + 0x00u, &word));
    CHECK_EQ_INT(word, 0x43424140u);
    uint16_t half = 0u;
    CHECK(dq_bus_read16(&bus, DQ_ROM_CARD_BASE + 0x02u, &half));
    CHECK_EQ_INT(half, 0x4342u);
    uint8_t byte = 0u;
    CHECK(dq_bus_read8(&bus, DQ_ROM_CARD_BASE + 0x3Fu, &byte));
    CHECK_EQ_INT(byte, 0x7Fu);
    /* Read-only: a write is refused by the bus, not stored. */
    const uint32_t faults = bus.fault_count;
    CHECK(!dq_bus_write8(&bus, DQ_ROM_CARD_BASE, 0x00u));
    CHECK_EQ_INT(bus.fault_count, faults + 1u);
    /* One byte past the image is outside the region: unmapped, not zero. */
    CHECK(!dq_bus_read8(&bus, DQ_ROM_CARD_BASE + 0x40u, &byte));
    dq_rom_window_close(&window);
    CHECK(!dq_rom_window_present(&window));
}

TEST_CASE(test_rom_file_source) {
    static const char *path = "build/host/rom-window-test.bin";
    fill_image();
    FILE *out = fopen(path, "wb");
    CHECK(out != NULL);
    if (out == NULL) {
        return;
    }
    CHECK_EQ_INT(fwrite(s_image, 1u, sizeof s_image, out), sizeof s_image);
    CHECK_EQ_INT(fclose(out), 0);

    dq_rom_window window;
    dq_rom_window_init(&window);
    size_t size = 0u;
    CHECK(!dq_rom_window_open(&window, DQ_ROM_BIOS9_BASE,
                              "build/host/definitely-missing.bin", &size));
    CHECK(dq_rom_window_open(&window, DQ_ROM_BIOS9_BASE, path, &size));
    CHECK_EQ_INT(size, sizeof s_image);
    CHECK_EQ_INT(dq_rom_window_base(&window), DQ_ROM_BIOS9_BASE);
    CHECK(dq_rom_window_present(&window));

    uint32_t value = 0u;
    CHECK(dq_rom_window_read(&window, DQ_ROM_BIOS9_BASE + 0x02u, 2u, &value));
    CHECK_EQ_INT(value, 0x4342u);
    CHECK(dq_rom_window_read(&window, DQ_ROM_BIOS9_BASE + 0x20u, 4u, &value));
    CHECK_EQ_INT(value, 0x63626160u);
    /* Reading past the end of a file-backed image refuses the same way. */
    CHECK(!dq_rom_window_read(&window, DQ_ROM_BIOS9_BASE + 0x40u, 1u, &value));
    dq_rom_window_close(&window);
    CHECK(!dq_rom_window_present(&window));
    CHECK_EQ_INT(remove(path), 0);
}

void test_rom_window_all(void);
void test_rom_window_all(void) {
    test_rom_memory_source_reads();
    test_rom_without_source_refuses();
    test_rom_bios9_base();
    test_rom_bus_region();
    test_rom_file_source();
}
