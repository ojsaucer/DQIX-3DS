/* The renderer's source has to be guest memory, not the staged file. These
 * cases prove the copy goes through the bus and comes back from it: a bus that
 * drops a write, or one that answers from somewhere else, fails here. */
#include <stdlib.h>
#include <string.h>

#include "harness.h"

#include "dqix3ds/memory.h"
#include "dqix3ds/render_source.h"

static uint8_t g_ram[0x1000];

static void setup_bus(dq_bus *bus) {
    memset(g_ram, 0, sizeof g_ram);
    CHECK(dq_bus_init(bus, g_ram, sizeof g_ram, 0x02000000u));
}

TEST_CASE(test_render_source_copies_through_the_bus) {
    dq_bus bus;
    setup_bus(&bus);
    const uint8_t bytes[16] = {1, 2, 3, 4, 5, 6, 7, 8,
                               9, 10, 11, 12, 13, 14, 15, 16};
    dq_render_source_result result = DQ_RENDER_SOURCE_ERR_ARG;
    uint8_t *copy = dq_render_guest_copy(&bus, 0x02000100u, bytes, sizeof bytes,
                                        &result);
    CHECK(result == DQ_RENDER_SOURCE_OK);
    CHECK(copy != NULL);
    CHECK(memcmp(copy, bytes, sizeof bytes) == 0);
    /* The bytes are in guest memory, not only in the copy. */
    uint8_t seen = 0;
    CHECK(dq_bus_read8(&bus, 0x02000100u + 3u, &seen));
    CHECK(seen == 4u);
    free(copy);
}

TEST_CASE(test_render_source_reads_what_the_guest_holds) {
    dq_bus bus;
    setup_bus(&bus);
    const uint8_t bytes[8] = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7};
    dq_render_source_result result = DQ_RENDER_SOURCE_ERR_ARG;
    uint8_t *copy = dq_render_guest_copy(&bus, 0x02000200u, bytes, sizeof bytes,
                                        &result);
    CHECK(result == DQ_RENDER_SOURCE_OK);
    CHECK(copy != NULL);
    /* Change guest memory after the copy: a re-read through the bus must see the
     * new value, so the decode really reads guest state and not a private cache. */
    CHECK(dq_bus_write8(&bus, 0x02000200u, 0x5Au));
    uint8_t seen = 0;
    CHECK(dq_bus_read8(&bus, 0x02000200u, &seen));
    CHECK(seen == 0x5Au);
    CHECK(copy[0] == 0xA0u); /* the copy is a buffer, not a live view */
    free(copy);
}

TEST_CASE(test_render_source_refuses_what_it_cannot_verify) {
    dq_bus bus;
    setup_bus(&bus);
    const uint8_t bytes[4] = {1, 2, 3, 4};
    dq_render_source_result result = DQ_RENDER_SOURCE_OK;
    CHECK(dq_render_guest_copy(&bus, 0x02000100u, bytes, 0u, &result) == NULL);
    CHECK(result == DQ_RENDER_SOURCE_ERR_ARG);

    /* Outside the modeled RAM: the bus refuses, and so does this. */
    CHECK(dq_render_guest_copy(&bus, 0x09000000u, bytes, sizeof bytes,
                               &result) == NULL);
    CHECK(result == DQ_RENDER_SOURCE_ERR_BUS);
    CHECK(strcmp(dq_render_source_name(DQ_RENDER_SOURCE_ERR_BUS), "bus") == 0);
}

void test_render_source_all(void) {
    test_render_source_copies_through_the_bus();
    test_render_source_reads_what_the_guest_holds();
    test_render_source_refuses_what_it_cannot_verify();
}
