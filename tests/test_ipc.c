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

TEST_CASE(test_ipc_peer_consumes_the_send_fifo) {
    dq_ipc alone;
    dq_ipc partnered;
    dq_ipc_init(&alone);
    dq_ipc_init(&partnered);
    dq_ipc_enable_peer(&partnered);
    dq_ipc_write_control(&alone, DQ_IPC_CNT_ENABLE);
    dq_ipc_write_control(&partnered, DQ_IPC_CNT_ENABLE);

    /* Without a partner sixteen words fill the FIFO and the seventeenth is
     * dropped; that is the state the ARM9's retry loop cannot leave. */
    for (unsigned i = 0; i < DQ_IPC_FIFO_DEPTH; i++) {
        dq_ipc_write_send(&alone, i);
    }
    CHECK_EQ_INT(alone.send_count, DQ_IPC_FIFO_DEPTH);
    CHECK_EQ_INT(dq_ipc_read_control(&alone) & DQ_IPC_CNT_SEND_FULL,
                 DQ_IPC_CNT_SEND_FULL);
    dq_ipc_write_send(&alone, 0xFFFFu);
    CHECK_EQ_INT(alone.words_dropped_full, 1u);
    CHECK_EQ_INT(alone.send_count, DQ_IPC_FIFO_DEPTH);

    /* With the partner, every word is read out at once: no slot is ever
     * full, so `SendCommandToArm7` succeeds on its first attempt. */
    for (unsigned i = 0; i < 40u; i++) {
        dq_ipc_write_send(&partnered, i);
        CHECK_EQ_INT(partnered.send_count, 0u);
    }
    CHECK_EQ_INT(partnered.words_sent, 40u);
    CHECK_EQ_INT(partnered.peer_words_taken, 40u);
    CHECK_EQ_INT(partnered.words_dropped_full, 0u);
    CHECK_EQ_INT(dq_ipc_read_control(&partnered) & DQ_IPC_CNT_SEND_FULL, 0u);
    CHECK_EQ_INT(dq_ipc_read_control(&partnered) & DQ_IPC_CNT_SEND_EMPTY,
                 DQ_IPC_CNT_SEND_EMPTY);

    /* It is a consumer, not a reply: the receive FIFO stays empty. */
    uint32_t value = 0u;
    CHECK(!dq_ipc_read_recv(&partnered, &value));
    CHECK_EQ_INT(dq_ipc_read_control(&partnered) & DQ_IPC_CNT_RECV_EMPTY,
                 DQ_IPC_CNT_RECV_EMPTY);
}

TEST_CASE(test_ipc_peer_does_not_touch_control) {
    dq_ipc ipc;
    dq_ipc_init(&ipc);
    dq_ipc_write_control(&ipc, 0xC408u);
    const uint16_t before = dq_ipc_read_control(&ipc);
    dq_ipc_enable_peer(&ipc);
    CHECK_EQ_INT(dq_ipc_read_control(&ipc), before);
}

/* The side-1 registration is a shared-main-RAM word, not an IPC register.
 *
 * ARM9 side: `IsIPCCommandHandlerRegistered(id, side)` (0x020CAE70) reads
 * `[0x027FFC00 + side*4 + 0x388]`, i.e. 0x027FFF8C for side 1. ARM7 side:
 * 0x023865FC does `mov r0,#0xC` then `bl SetArm7IPCCommandHandler`, whose
 * setter (0x02386C80) sets that bit with `str r1,[r3,#0x38c]`, r3 from pool
 * 0x02386C94 = 0x027FFC00. The model supplies exactly that word.
 */
TEST_CASE(test_ipc_peer_registration_is_shared_ram_side1_bits_c_and_d) {
    CHECK_EQ_INT(DQ_IPC_SHARED_BLOCK, 0x027FFC00u);
    CHECK_EQ_INT(DQ_IPC_SIDE_MASK0_ADDR, 0x027FFF88u);
    CHECK_EQ_INT(DQ_IPC_SIDE_MASK1_ADDR, 0x027FFF8Cu);
    /* Three ids, each transcribed from the ARM7's registration site: 12
     * (0x02386618), 13 (0x0238F8A4/0x0238F8B8) and 8 (0x0238CD08, the site the
     * ARM9's func_020ce270 polls for). */
    CHECK_EQ_INT(dq_ipc_peer_command_mask(),
                 (1u << 0x0Cu) | (1u << 0x0Du) | (1u << 0x08u));

    /* Side 0 stays clear: the ARM9 writes that mask itself, and its own
     * initialiser clears it (0x020CAD54). Claiming side-0 bits here would
     * hide a missing ARM9 registration. */
    CHECK_EQ_INT(dq_ipc_peer_command_mask() & 1u, 0u);
    /* The bits the ARM9 polls for are the ones the ARM7 registers, and no
     * other bit is claimed: the same ARM7 block also registers 16 and 17, but
     * nothing on the ARM9 side polls them yet. */
    CHECK_EQ_INT(dq_ipc_peer_command_mask() & (1u << 0x0Cu), 1u << 0x0Cu);
    CHECK_EQ_INT(dq_ipc_peer_command_mask() & (1u << 0x0Du), 1u << 0x0Du);
    CHECK_EQ_INT(dq_ipc_peer_command_mask() & (1u << 0x08u), 1u << 0x08u);
    CHECK_EQ_INT(dq_ipc_peer_command_mask() & ~0x3100u, 0u);
}

void test_ipc_all(void) {
    test_ipc_peer_disabled_reads_zero();
    test_ipc_peer_starts_at_eight();
    test_ipc_peer_advances_only_on_matching_echo();
    test_ipc_peer_walks_down_to_zero_and_stops();
    test_ipc_peer_does_not_touch_control();
    test_ipc_peer_consumes_the_send_fifo();
    test_ipc_peer_registration_is_shared_ram_side1_bits_c_and_d();
}
