#include "dqix3ds/ipc.h"

#include <string.h>

void dq_ipc_init(dq_ipc *ipc) {
    if (ipc) memset(ipc, 0, sizeof *ipc);
}

void dq_ipc_enable_peer(dq_ipc *ipc) {
    if (!ipc) return;
    /* The firmware's first send is 8: `mov r5,#8` at 0x02386bdc. */
    ipc->peer_active = true;
    ipc->peer_send = 8u;
    ipc->peer_advances = 0u;
    ipc->peer_words_taken = 0u;
    ipc->peer_replies = 0u;
}

uint32_t dq_ipc_peer_command_mask(void) {
    /* The ids the ARM9 polls, each transcribed from the ARM7's own registration
     * site and the same enable literal: 0x0C at 0x02386618/0x02386620, 0x0D at
     * 0x0238F8A4/0x0238F8B8, and 0x08 at 0x0238CD08 (`mov r0,#8`), which the
     * boot path enters with `r1` = 1 from the literal at 0x0238CDA4. The setter
     * 0x02386C48 then ors `1 << id` into `[0x027FFC00+0x38C]`, the word the
     * ARM9 reads as `IsIPCCommandHandlerRegistered(id, side 1)`. Id 8 is listed
     * because the firmware registers it, not because a poll needed a pass.
     * Registering any other id here would still claim peer behaviour this model
     * has not established. */
    return (1u << DQ_IPC_PEER_COMMAND) | (1u << DQ_IPC_PEER_COMMAND_START) |
           (1u << DQ_IPC_PEER_COMMAND_HANDLER8);
}

uint16_t dq_ipc_read_sync(const dq_ipc *ipc) {
    /* Only bits 0-3 are readable: the received nibble. With no ARM7 peer it is
     * zero, which is what an idle bus reads on hardware; with the firmware
     * model enabled it is the nibble that partner is currently sending. */
    if (!ipc) return 0u;
    return ipc->peer_active ? (uint16_t)(ipc->peer_send & 0x0Fu) : 0u;
}

void dq_ipc_write_sync(dq_ipc *ipc, uint16_t value) {
    if (!ipc) return;
    /* Bits 8-11 are the data to send. Bits 0-3 are read-only and read back as
     * zero, so they are not stored; the other bits are reserved. */
    ipc->sync_send = (uint16_t)((value >> 8u) & 0x0Fu);
    ipc->sync_writes++;
    /* The partner's loop advances only when it reads back the value it sent
     * (0x02386c08), and it walks 8,7..0 (`mov r5,#8` / `sub r5,#1`). An echo
     * of the current nibble is that acknowledgement. */
    if (ipc->peer_active && ipc->sync_send == ipc->peer_send &&
        ipc->peer_send > 0u) {
        ipc->peer_send--;
        ipc->peer_advances++;
    }
}

uint16_t dq_ipc_read_control(const dq_ipc *ipc) {
    if (!ipc) return 0u;
    uint16_t v = (uint16_t)(ipc->control & (DQ_IPC_CNT_SEND_IRQ |
                                            DQ_IPC_CNT_RECV_IRQ |
                                            DQ_IPC_CNT_ENABLE));
    /* Status bits, from the FIFO state this model actually has. */
    if (ipc->send_count == 0u) v |= DQ_IPC_CNT_SEND_EMPTY;
    if (ipc->send_count >= DQ_IPC_FIFO_DEPTH) v |= DQ_IPC_CNT_SEND_FULL;
    if (ipc->recv_count == 0u) v |= DQ_IPC_CNT_RECV_EMPTY;
    if (ipc->recv_count >= DQ_IPC_FIFO_DEPTH) v |= DQ_IPC_CNT_RECV_FULL;
    return v;
}

void dq_ipc_write_control(dq_ipc *ipc, uint16_t value) {
    if (!ipc) return;
    ipc->control = (uint16_t)(value & (DQ_IPC_CNT_SEND_IRQ |
                                       DQ_IPC_CNT_RECV_IRQ |
                                       DQ_IPC_CNT_ENABLE));
    if (value & DQ_IPC_CNT_SEND_CLEAR) {
        /* Bit 3 empties the send FIFO; it is not stored and reads back 0. */
        ipc->send_head = 0u;
        ipc->send_count = 0u;
        ipc->cleared_send++;
    }
    ipc->control_writes++;
}

bool dq_ipc_send_ready(const dq_ipc *ipc) {
    return ipc && (ipc->control & DQ_IPC_CNT_ENABLE) != 0u &&
           ipc->send_count < DQ_IPC_FIFO_DEPTH;
}

void dq_ipc_write_send(dq_ipc *ipc, uint32_t value) {
    if (!ipc) return;
    if (!dq_ipc_send_ready(ipc)) {
        /* Hardware ignores a push while the FIFO is disabled or full. Counted
         * so a run that depends on delivery is visible rather than silent. */
        ipc->words_dropped_full++;
        return;
    }
    ipc->send_fifo[(ipc->send_head + ipc->send_count) % DQ_IPC_FIFO_DEPTH] =
        value;
    ipc->send_count++;
    ipc->words_sent++;
    if (ipc->peer_active) {
        /* The partner reads the word out at once (see dq_ipc_enable_peer):
         * the slot is free again before the ARM9 looks at IPCFIFOCNT. */
        ipc->send_head = (ipc->send_head + 1u) % DQ_IPC_FIFO_DEPTH;
        ipc->send_count--;
        ipc->peer_words_taken++;
    }
    /* The one answered command (see dq_ipc_enable_peer): channel 13 with the
     * argument's low six bits 1 gets the ARM7's readiness event back. */
    if (ipc->peer_active &&
        (value & 0x1Fu) == DQ_IPC_PEER_REPLY_COMMAND &&
        ((value >> 6u) & 0x3Fu) == DQ_IPC_PEER_REPLY_ARGUMENT_LOW6 &&
        ipc->recv_count < DQ_IPC_FIFO_DEPTH) {
        ipc->recv_fifo[(ipc->recv_head + ipc->recv_count) % DQ_IPC_FIFO_DEPTH] =
            DQ_IPC_PEER_REPLY_WORD;
        ipc->recv_count++;
        ipc->peer_replies++;
    }
}

bool dq_ipc_read_recv(dq_ipc *ipc, uint32_t *value) {
    if (!ipc) return false;
    ipc->recv_reads++;
    if (ipc->recv_count == 0u) return false;
    if (value) *value = ipc->recv_fifo[ipc->recv_head];
    ipc->recv_head = (ipc->recv_head + 1u) % DQ_IPC_FIFO_DEPTH;
    ipc->recv_count--;
    return true;
}

uint32_t dq_ipc_pending_sends(const dq_ipc *ipc) {
    return ipc ? ipc->send_count : 0u;
}
