/* ARM9 side of the DS IPC block: IPCSYNC, IPCFIFOCNT, IPCFIFOSEND.
 *
 * One implementation, used by the runtime (`ds_mmio`) and by the reset-path
 * harness, the same way `guest_irq` is. There is no ARM7 peer in this port
 * (CTR-173: the only ARM7-facing surface is IPC, and a peer would add a second
 * CPU and map before any gameplay benefit), so the model supplies the
 * documented ARM9-side register behaviour and *no* peer data: the receive
 * nibble reads 0 and the receive FIFO is empty by construction.
 *
 * Register semantics follow GBATEK's "DS Inter Process Communication":
 *
 *   IPCSYNC    0x04000180  bit 0-3  received data (read-only, from the peer)
 *                          bit 8-11 data to send (write-only)
 *   IPCFIFOCNT 0x04000184  bit 0    send FIFO empty        (read-only, 1 here)
 *                          bit 1    send FIFO full         (read-only)
 *                          bit 2    send-FIFO-empty IRQ enable
 *                          bit 3    clear send FIFO        (write-only)
 *                          bit 8    receive FIFO empty     (read-only, 1 here)
 *                          bit 9    receive FIFO full      (read-only, 0 here)
 *                          bit 10   receive-not-empty IRQ enable
 *                          bit 14   error, acknowledgement of bit 15 (read-only)
 *                          bit 15   FIFO enable
 *   IPCFIFOSEND 0x04000188  32-bit word appended to the send FIFO
 *   IPCFIFORECV 0x04100000  32-bit word popped from the receive FIFO (empty)
 *
 * The send FIFO is kept because "the ARM9 pushed N words nobody consumed" is
 * evidence an ARM7 service would have to answer; it is not silently dropped.
 */
#ifndef DQIX3DS_IPC_H
#define DQIX3DS_IPC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_IPC_SYNC 0x04000180u
#define DQ_IPC_CONTROL 0x04000184u
#define DQ_IPC_SEND 0x04000188u
#define DQ_IPC_RECV 0x04100000u

#define DQ_IPC_FIFO_DEPTH 16u

/* IPCFIFOCNT bits. */
#define DQ_IPC_CNT_SEND_EMPTY 0x0001u
#define DQ_IPC_CNT_SEND_FULL 0x0002u
#define DQ_IPC_CNT_SEND_IRQ 0x0004u
#define DQ_IPC_CNT_SEND_CLEAR 0x0008u
#define DQ_IPC_CNT_RECV_EMPTY 0x0100u
#define DQ_IPC_CNT_RECV_FULL 0x0200u
#define DQ_IPC_CNT_RECV_IRQ 0x0400u
#define DQ_IPC_CNT_ERROR 0x4000u
#define DQ_IPC_CNT_ENABLE 0x8000u

typedef struct dq_ipc {
    uint16_t sync_send;   /* last nibble written for the peer (write-only) */
    uint16_t control;     /* sticky bits: IRQ enables and enable */
    uint32_t send_fifo[DQ_IPC_FIFO_DEPTH];
    uint32_t send_head;
    uint32_t send_count;

    /* Optional sync partner, modelled from the game's own ARM7 firmware.
     * Disabled by default so the bare ARM9-side model stays unchanged. */
    bool peer_active;
    uint8_t peer_send;        /* nibble the partner currently sends */
    uint32_t peer_advances;   /* times the ARM9 echoed it and it stepped */

    /* Diagnostics: what the guest actually did. */
    uint32_t sync_writes;
    uint32_t control_writes;
    uint32_t words_sent;
    uint32_t words_dropped_full;
    uint32_t recv_reads;      /* reads of IPCFIFORECV, always empty here */
    uint32_t cleared_send;    /* IPCFIFOCNT bit 3 (clear send FIFO) writes */
} dq_ipc;

void dq_ipc_init(dq_ipc *ipc);

/* Enable the ARM7 sync partner the reset path waits for.
 *
 * Evidence (build/tmp/extract-usa/arm7/arm7.bin, loaded at 0x02380000 per
 * arm7.yaml, arm-none-eabi-objdump -b binary -m arm):
 *   0x02386bdc  mov  r5, #8        ; first nibble the ARM7 sends
 *   0x02386bf0  lsl  r0, r5, #8
 *   0x02386bf4  strh r0, [r8]      ; IPCSYNC = r5 << 8
 *   0x02386bfc  bl   delay
 *   0x02386c00  ldrh r0, [r8]      ; read IPCSYNC back
 *   0x02386c04  and  r0, r0, #15
 *   0x02386c08  cmp  r0, r5        ; expects the ARM9 to have echoed r5
 *   0x02386c10  sub  r5, r5, #1
 *   0x02386c18  bge  loop
 * The ARM9 side (0x020CADA4..0x020CADEC) reads the nibble, echoes it, and
 * waits for the received nibble to change, so one echo advances the partner
 * by one and the wait ends on the next read. */
void dq_ipc_enable_peer(dq_ipc *ipc);

uint16_t dq_ipc_read_sync(const dq_ipc *ipc);
void dq_ipc_write_sync(dq_ipc *ipc, uint16_t value);

uint16_t dq_ipc_read_control(const dq_ipc *ipc);
void dq_ipc_write_control(dq_ipc *ipc, uint16_t value);

void dq_ipc_write_send(dq_ipc *ipc, uint32_t value);

/* The receive FIFO is empty (no peer), so this always returns false and does
 * not write *value. It exists so a caller cannot "read" data that was never
 * received. */
bool dq_ipc_read_recv(dq_ipc *ipc, uint32_t *value);

/* Enabled and room for another word? */
bool dq_ipc_send_ready(const dq_ipc *ipc);
uint32_t dq_ipc_pending_sends(const dq_ipc *ipc);

#ifdef __cplusplus
}
#endif

#endif
