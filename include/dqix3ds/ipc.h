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

/* The ARM7's readiness event, decoded from its own image.
 *
 * Sender: 0x0238F814 on the ARM7 is `SendCommandToArm7(13, r0, 0)` with a
 * `WaitByLoop` retry, and its only caller at 0x0238FA28 loads r0 = 1 before
 * `bl 0x238F814` (file-virtual addresses in arm7.bin, loaded at 0x02380000).
 * Word layout, from the ARM9's own IPC.cpp union: bits 0-4 channel, bit 5
 * flag, bits 6+ argument. So the event word is `0x0D | (1 << 6)` = 0x4D.
 *
 * The ARM9 side waiting for it: func_020d18a4 does `if ((arg & 0x3F) == 1)
 * data_0211214c = 1`, and 0x0211214C is what func_020d16b0 polls at
 * 0x020D184C. IE at that stop is 1 << 18, FIFO receive not empty. */
#define DQ_IPC_PEER_REPLY_WORD (0x0Du | (1u << 6))
#define DQ_IPC_PEER_REPLY_COMMAND 0x0Du
#define DQ_IPC_PEER_REPLY_ARGUMENT_LOW6 1u

/* Shared IPC control block in main RAM (0x02000000-0x023FFFFF), the one part
 * of the handshake that is *not* a register: both CPUs address it directly.
 *
 *   +0x388  side-0 command-handler mask, 0x027FFF88
 *   +0x38C  side-1 command-handler mask, 0x027FFF8C
 *
 * ARM9 evidence (arm9.bin): `SetArm9IPCCommandHandler` at 0x020CAE24 stores the
 * handler into table 0x021116A8 and sets/clears bit `id` of [0x027FFC00+0x388]
 * (pool 0x020CAE6C = 0x027FFC00, `str r1,[r3,#0x388]` at 0x020CAE5C);
 * `IsIPCCommandHandlerRegistered` at 0x020CAE70 computes
 * `base + side*4 + 0x388` (pool 0x020CAE90), which is +0x38C for side 1.
 * No instruction in the ARM9 image mentions 0x38C, so the ARM9 never writes
 * the side-1 mask itself.
 *
 * ARM7 evidence (arm7.bin at 0x02380000): its twin initialiser clears
 * [0x027FFC00+0x38C] (`str r2,[r0,#0x38c]` at 0x02386B80, pool
 * 0x02386C30 = 0x027FFC00) and zeroes its own table 0x0380918C; its
 * setter 0x02386C48 stores into that table and sets/clears bit `id` of
 * [0x027FFC00+0x38C] (`str r1,[r3,#0x38c]` at 0x02386C80, pool 0x02386C94);
 * and 0x023865FC does `mov r0,#0xC` (0x02386618) then
 * `bl SetArm7IPCCommandHandler` (0x02386620). So the transport for the mask is
 * a plain shared-RAM write by the ARM7, not a FIFO message. */
#define DQ_IPC_SHARED_BLOCK 0x027FFC00u
#define DQ_IPC_SIDE_MASK0_ADDR (DQ_IPC_SHARED_BLOCK + 0x388u)
#define DQ_IPC_SIDE_MASK1_ADDR (DQ_IPC_SHARED_BLOCK + 0x38Cu)

/* The commands the ARM7 registers at boot, and therefore the bits of the
 * side-1 mask the port supplies.
 *
 *   id 12  func_020c983c waits on it (0x020C9860 `mov r5,#12`); the ARM7
 *          registers it at 0x02386618/0x02386620.
 *   id 13  func_020d15fc waits on it (0x020D162C `mov r5,#13`, loop
 *          0x020D1634..0x020D1644) before registering its own handler 13
 *          (0x020D1650) and running its start-up (0x020D1654); the ARM7
 *          registers it twice at 0x0238F8A4/0x0238F8B8.
 *
 * The same ARM7 block registers 16 (0x0238F8C0) and 17 (0x0238F8CC) in the
 * same sequence. They are deliberately *not* claimed here: no ARM9 code path
 * reached so far polls them, and seeding bits nothing reads would be state
 * invented rather than transcribed. */
#define DQ_IPC_PEER_COMMAND 0x0Cu
#define DQ_IPC_PEER_COMMAND_START 0x0Du
/* id 8: registered by the ARM7 boot path at 0x0238CD08 (`mov r0,#8`, then
 * `bl 0x02386C48` with `r1` = 1 from the literal at 0x0238CDA4), which sets bit
 * 8 of the side-1 mask. The ARM9 polls it in func_020ce270. Named here so the
 * mask above reads as a transcription, not a flag. */
#define DQ_IPC_PEER_COMMAND_HANDLER8 0x08u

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

    /* ARM7 -> ARM9 words, in arrival order. The peer model posts exactly one
     * (DQ_IPC_PEER_REPLY_WORD) so far; nothing else may fill it. */
    uint32_t recv_fifo[DQ_IPC_FIFO_DEPTH];
    uint32_t recv_head;
    uint32_t recv_count;
    uint32_t peer_replies;

    /* Optional sync partner, modelled from the game's own ARM7 firmware.
     * Disabled by default so the bare ARM9-side model stays unchanged. */
    bool peer_active;
    uint8_t peer_send;        /* nibble the partner currently sends */
    uint32_t peer_advances;   /* times the ARM9 echoed it and it stepped */
    /* Words the peer read out of the ARM9's send FIFO. The model's partner
     * reads immediately (see dq_ipc_enable_peer), so this equals words_sent
     * while the FIFO is enabled. */
    uint32_t peer_words_taken;

    /* Diagnostics: what the guest actually did. */
    uint32_t sync_writes;
    uint32_t control_writes;
    uint32_t words_sent;
    uint32_t words_dropped_full;
    uint32_t recv_reads;      /* reads of IPCFIFORECV */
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
 * by one and the wait ends on the next read.
 *
 * It also makes the partner CONSUME the ARM9's send FIFO, immediately and
 * completely. The ARM9's `SendCommandToArm7` (0x020C9D74) returns
 * `SendQueueFull` while IPCFIFOCNT bit 1 is set and the caller retries in a
 * `WaitByLoop(1)` loop (`func_020d1564`); on hardware the ARM7 reads
 * IPCFIFORECV and frees the slot, and without a consumer that loop cannot end.
 * An immediate read is the zero-latency form of that documented fact.
 *
 * Finally, it answers ONE command: a send whose channel is 13 and whose
 * argument's low six bits are 1 posts DQ_IPC_PEER_REPLY_WORD into the receive
 * FIFO. That is the ARM7's own readiness event (sender site in the comment on
 * DQ_IPC_PEER_REPLY_WORD), the event `func_020d16b0` waits for. Every other
 * command is still silent: the model cites a producer or says nothing. */
void dq_ipc_enable_peer(dq_ipc *ipc);

/* The side-1 mask word the ARM7 peer's boot registration leaves at
 * DQ_IPC_SIDE_MASK1_ADDR: bits DQ_IPC_PEER_COMMAND and DQ_IPC_PEER_COMMAND_START
 * set, everything else clear. The block itself is ordinary main RAM, so a
 * caller copies this value into guest memory (the harness fixture; the
 * runtime's guest window). Transcribed from the two ARM7 registration sites in
 * the comment above, not inferred from a passing poll. */
uint32_t dq_ipc_peer_command_mask(void);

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
