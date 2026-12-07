/* IPC sync-partner tests.
 *
 * The partner is modelled from the game's own ARM7 firmware
 * (build/tmp/extract-usa/arm7/arm7.bin at 0x02380000): it sends nibbles 8..0
 * (0x02386bdc `mov r5,#8`, 0x02386bf0-0x02386bf4 write, 0x02386c00-0x02386c08
 * read back and compare, 0x02386c10 decrement), and the ARM9 reset path
 * (0x020CADA4..0x020CADEC) echoes the received nibble and waits for it to
 * change. The tests pin that contract: one echo advances the partner, a
 * non-matching write does not, and the walk ends at zero.
 */
#include "harness.h"

#include "dqix3ds/ipc.h"

#include <stdint.h>

TEST_CASE(test_ipc_peer_disabled_reads_zero) {
    dq_ipc ipc;
    dq_ipc_init(&ipc);
    CHECK_EQ_INT(dq_ipc_read_sync(&ipc), 0u);
    dq_ipc_write_sync(&ipc, (uint16_t)(8u << 8));
    CHECK_EQ_INT(dq_ipc_read_sync(&ipc), 0u);
    CHECK_EQ_INT(ipc.peer_advances, 0u);
}

TEST_CASE(test_ipc_peer_starts_at_eight) {
    dq_ipc ipc;
    dq_ipc_init(&ipc);
    dq_ipc_enable_peer(&ipc);
    /* `mov r5,#8` at 0x02386bdc: the first nibble the ARM7 sends. */
    CHECK_EQ_INT(dq_ipc_read_sync(&ipc), 8u);
    CHECK_EQ_INT(ipc.peer_advances, 0u);
}

TEST_CASE(test_ipc_peer_advances_only_on_matching_echo) {
    dq_ipc ipc;
    dq_ipc_init(&ipc);
    dq_ipc_enable_peer(&ipc);

    /* A different value is not an acknowledgement. */
    dq_ipc_write_sync(&ipc, (uint16_t)(3u << 8));
    CHECK_EQ_INT(dq_ipc_read_sync(&ipc), 8u);
    CHECK_EQ_INT(ipc.peer_advances, 0u);

    /* Echoing the sent nibble advances it, so the ARM9's wait ends. */
    dq_ipc_write_sync(&ipc, (uint16_t)(8u << 8));
    CHECK_EQ_INT(dq_ipc_read_sync(&ipc), 7u);
    CHECK_EQ_INT(ipc.peer_advances, 1u);
}

TEST_CASE(test_ipc_peer_walks_down_to_zero_and_stops) {
    dq_ipc ipc;
    dq_ipc_init(&ipc);
    dq_ipc_enable_peer(&ipc);

    for (uint16_t n = 8u; n > 0u; --n) {
        CHECK_EQ_INT(dq_ipc_read_sync(&ipc), n);
        dq_ipc_write_sync(&ipc, (uint16_t)(n << 8));
    }
    CHECK_EQ_INT(dq_ipc_read_sync(&ipc), 0u);
    CHECK_EQ_INT(ipc.peer_advances, 8u);

    /* At zero the firmware loop has ended; a further echo does not wrap. */
    dq_ipc_write_sync(&ipc, 0u);
    CHECK_EQ_INT(dq_ipc_read_sync(&ipc), 0u);
    CHECK_EQ_INT(ipc.peer_advances, 8u);
}

TEST_CASE(test_ipc_peer_does_not_touch_control) {
    dq_ipc ipc;
    dq_ipc_init(&ipc);
    dq_ipc_write_control(&ipc, 0xC408u);
    const uint16_t before = dq_ipc_read_control(&ipc);
    dq_ipc_enable_peer(&ipc);
    CHECK_EQ_INT(dq_ipc_read_control(&ipc), before);
}

void test_ipc_all(void) {
    test_ipc_peer_disabled_reads_zero();
    test_ipc_peer_starts_at_eight();
    test_ipc_peer_advances_only_on_matching_echo();
    test_ipc_peer_walks_down_to_zero_and_stops();
    test_ipc_peer_does_not_touch_control();
}
