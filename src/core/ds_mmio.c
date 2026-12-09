#include "dqix3ds/ds_mmio.h"

#include <string.h>

static uint32_t width_mask(unsigned width) {
    return width == 4u ? UINT32_MAX : ((1u << (8u * width)) - 1u);
}

static uint32_t lane_shift(uint32_t base, uint32_t address) {
    return (address - base) * 8u;
}

/* Composes a naturally aligned lane access inside one small register block.
 * The bus rejects an unaligned MMIO access before these callbacks run, and
 * `width` is one of 1, 2, 4, so the shift is always inside the block. */
static uint32_t block_read(uint32_t block, uint32_t base, uint32_t address,
                           unsigned width) {
    return (block >> lane_shift(base, address)) & width_mask(width);
}

static uint32_t block_write(uint32_t block, uint32_t base, uint32_t address,
                            unsigned width, uint32_t value) {
    const uint32_t shift = lane_shift(base, address);
    const uint32_t mask = width_mask(width) << shift;
    return (block & ~mask) | ((value & width_mask(width)) << shift);
}

/* VCOUNT is a live line counter on hardware. No beam is modeled, so it reads 0
 * and the startup's wait-for-VBlank loop exits on its first poll. Writes are
 * defined as ignored by hardware; they are counted, not faulted. */
static uint32_t reg_vcount_read(void *context, uint32_t address,
                                unsigned width) {
    (void)address;
    (void)width;
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return 0;
}

static void reg_vcount_write(void *context, uint32_t address, uint32_t value,
                             unsigned width) {
    (void)address;
    (void)value;
    (void)width;
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->ignored_writes++;
}

/* IME is one bit. The crt0 writes the full literal 0x04000000 into it, which
 * hardware accepts and masks; so does this, and a read returns only bit 0. The
 * stored bit lives in guest_irq, which also gates delivery with it. */
static uint32_t reg_ime_read(void *context, uint32_t address, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    const uint32_t shift = lane_shift(DQ_DS_REG_IME, address);
    return ((io->irq.ime >> shift) & width_mask(width)) & 1u;
}

static void reg_ime_write(void *context, uint32_t address, uint32_t value,
                          unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    if (address == DQ_DS_REG_IME && width >= 1u) {
        /* Only bit 0 exists; every other lane is dropped. */
        dq_guest_irq_write_ime(&io->irq, value);
    }
}

/* DISPSTAT: the guest's three enables are stored; bit 0 is the status flag the
 * VBlank tick sets. Writes keep only bits 0-5 (bits 6-7 are unused, 8-15 hold
 * VCount, which this model does not track), and a read returns the enables plus
 * the current flag, as hardware does. */
static uint32_t reg_dispstat_read(void *context, uint32_t address,
                                  unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    const uint32_t shift = lane_shift(DQ_DS_REG_DISPSTAT, address);
    return ((uint32_t)io->dispstat >> shift) & width_mask(width);
}

static void reg_dispstat_write(void *context, uint32_t address,
                               uint32_t value, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    const unsigned shift = lane_shift(DQ_DS_REG_DISPSTAT, address);
    const uint32_t written = (value & width_mask(width)) << shift;
    /* Only the enables are the guest's; the status flag is hardware's, so it
     * is never cleared or set by a write. */
    const uint16_t touched =
        (uint16_t)(DQ_DS_DISPSTAT_ENABLE_MASK & (width_mask(width) << shift));
    io->dispstat = (uint16_t)((io->dispstat & (uint16_t)~touched) |
                              (written & DQ_DS_DISPSTAT_ENABLE_MASK));
}

void dq_ds_io_vblank(dq_ds_io *io) {
    if (io == NULL) {
        return;
    }
    io->dispstat = (uint16_t)(io->dispstat | DQ_DS_DISPSTAT_VBLANK_FLAG);
    if ((io->dispstat & DQ_DS_DISPSTAT_VBLANK_IRQ) != 0u) {
        dq_guest_irq_raise(&io->irq, DQ_GUEST_IF_VBLANK);
    }
}

/* TIMER0's counter and control. Initialize64BitTimer writes the control and
 * the counter, GetCurrentTimestamp reads the counter, and the divider lives in
 * guest_irq: writing the counter sets both the reload and the counter (GBATEK),
 * and the control halfword selects the prescaler, cascade, IRQ-on-overflow and
 * start. The block read is therefore the live counter, not a stored copy. */
static uint32_t timer0_block(const dq_ds_io *io) {
    return (uint32_t)dq_guest_timer_counter(&io->irq, 0) |
           ((uint32_t)io->irq.timers[0].control << 16);
}

static uint32_t reg_timer0_read(void *context, uint32_t address,
                                unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return block_read(timer0_block(io), DQ_DS_REG_TIMER0_COUNT, address,
                       width);
}

static void reg_timer0_write(void *context, uint32_t address, uint32_t value,
                             unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    const uint32_t block = block_write(timer0_block(io),
                                       DQ_DS_REG_TIMER0_COUNT, address,
                                       width, value);
    /* A lane below +2 touches the counter register, a lane at or past +2 the
     * control halfword. A 32-bit write touches both. */
    if (address < DQ_DS_REG_TIMER0_CONTROL) {
        dq_guest_timer_write_counter(&io->irq, 0, (uint16_t)block);
    }
    if (address + width > DQ_DS_REG_TIMER0_CONTROL) {
        dq_guest_timer_set_control(&io->irq, 0, (uint16_t)(block >> 16));
    }
}

/* DISPCNT is a 32-bit register the SDK names (HWRegisters.h) and
 * func_020c3898 read-modify-writes: it stores what the game writes and
 * reads it back. No display, engine, layer or mode is modeled, so a value
 * here has no rendering effect. Its stored value starts at zero because this
 * loader does not run the DS firmware (see the header): a model boundary,
 * not a hardware claim. */
static uint32_t reg_dispcnt_read(void *context, uint32_t address,
                                 unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return block_read(io->dispcnt, DQ_DS_REG_DISPCNT, address, width);
}

static void reg_dispcnt_write(void *context, uint32_t address, uint32_t value,
                              unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->dispcnt = block_write(io->dispcnt, DQ_DS_REG_DISPCNT, address, width,
                              value);
}

/* DISPCNTSUB is the sub engine's DISPCNT, the same register at
 * 0x04001000. `main` clears bit 16 of it (0x02000CBC..0x02000CC4), so it is
 * stored and read back for the same reason and with the same limit: no
 * display, layer or engine effect is modeled. */
static uint32_t reg_dispcntsub_read(void *context, uint32_t address,
                                    unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return block_read(io->dispcntsub, DQ_DS_REG_DISPCNTSUB, address, width);
}

static void reg_dispcntsub_write(void *context, uint32_t address,
                                 uint32_t value, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->dispcntsub = block_write(io->dispcntsub, DQ_DS_REG_DISPCNTSUB, address,
                                 width, value);
}

/* EXMEMCNT hands each external slot to the ARM9 or the ARM7.
 * InitializeGamecardBusOwnership (0x020C6D7C) reads it at 0x020C6E00, sets bit
 * 11 and writes it back, reads it again, sets bit 7 and writes it back
 * (0x020C6E14..0x020C6E1C). The second read must see the first write, so the
 * register stores what the ARM9 wrote; a read returns it with GBATEK 2.4.3's
 * always-zero bits (8-10, 12) dropped. Bit 13 is documented "not used (always
 * set ?)", so it is stored rather than invented. The stored value starts at 0
 * because, like DISPCNT, this loader does not run the firmware that would
 * have assigned the GBA slot to the ARM7 before hand-over - a model boundary,
 * not a hardware claim. */
static uint32_t reg_exmemcnt_read(void *context, uint32_t address,
                                  unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return block_read(io->exmemcnt & DQ_DS_EXMEMCNT_READ_MASK,
                      DQ_DS_REG_EXMEMCNT, address, width);
}

static void reg_exmemcnt_write(void *context, uint32_t address, uint32_t value,
                               unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->exmemcnt = block_write(io->exmemcnt, DQ_DS_REG_EXMEMCNT, address,
                               width, value) &
                   DQ_DS_EXMEMCNT_READ_MASK;
}

/* The DMA block (0x040000B0..0x040000DF): four 12-byte channels, SAD, DAD,
 * CNT_L and CNT_H at +0, +4, +8 and +10. See include/dqix3ds/ds_mmio.h for
 * the evidence: the reset path's `DMAMemcpySynchronous16Bit` writes a channel
 * through 0x01FF84C0 and then polls enable clear, so a write that raises
 * enable on an immediate-start channel is retired here as a real copy. Every
 * control bit the copy relies on is named in the header; anything this model
 * cannot honour is refused and counted instead of being approximated. */
static uint32_t dma_load32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t dma_load16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static void dma_store16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static bool dma_offset(uint32_t address, uint32_t *offset) {
    const uint32_t off = address - DQ_DS_REG_DMA0;
    if (off >= DQ_DS_DMA_SIZE) {
        return false;
    }
    *offset = off;
    return true;
}

static uint32_t reg_dma_read(void *context, uint32_t address, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    uint32_t off = 0;
    if (!dma_offset(address, &off)) {
        return 0u; /* the bus only routes an in-block address here */
    }
    uint32_t value = 0;
    for (unsigned i = 0; i < width; i++) {
        value |= (uint32_t)io->dma_regs[off + i] << (8u * i);
    }
    return value;
}

/* Retires one immediate-start channel. The guest's own helper writes
 * CNT_L/CNT_H in one store, so the enable edge and the length arrive together;
 * the copy is synchronous, and clearing enable afterwards is the edge the
 * guest polls at 0x020C9D58. */
static void dma_retire_immediate(dq_ds_io *io, unsigned channel) {
    uint8_t *regs = io->dma_regs + channel * DQ_DS_DMA_CHANNEL_SIZE;
    uint32_t sad = dma_load32(regs);
    uint32_t dad = dma_load32(regs + 4);
    const uint32_t count = dma_load16(regs + 8);
    const uint16_t cnt_h = (uint16_t)dma_load16(regs + 10);

    /* Only the documented immediate start is modelled. VBlank/HBlank/special
     * timing, a DMA-interrupt end and a missing memory owner are refusals: the
     * enable bit stays set, so a guest waiting on it stops at a measured bound
     * instead of running on invented data. */
    if ((cnt_h & DQ_DS_DMA_START_MASK) != DQ_DS_DMA_START_IMMEDIATE) {
        io->dma_refusals++;
        io->dma_refused = DQ_DS_DMA_REFUSED_START_MODE;
        return;
    }
    if ((cnt_h & DQ_DS_DMA_IRQ_ON_END) != 0u) {
        io->dma_refusals++;
        io->dma_refused = DQ_DS_DMA_REFUSED_IRQ_ON_END;
        return;
    }
    if (io->dma_read == NULL || io->dma_write == NULL) {
        io->dma_refusals++;
        io->dma_refused = DQ_DS_DMA_REFUSED_NO_MEMORY;
        return;
    }
    const unsigned width = (cnt_h & DQ_DS_DMA_SIZE_32BIT) ? 4u : 2u;
    /* A zero length is not given a meaning here: GBATEK states the field is a
     * unit count but the transfer has not been observed on this path. */
    if (count == 0u) {
        io->dma_refusals++;
        io->dma_refused = DQ_DS_DMA_REFUSED_ZERO_LENGTH;
        return;
    }
    if ((sad & (width - 1u)) != 0u || (dad & (width - 1u)) != 0u) {
        io->dma_refusals++;
        io->dma_refused = DQ_DS_DMA_REFUSED_MISALIGNED;
        return;
    }
    const unsigned src = (cnt_h & DQ_DS_DMA_SRC_CONTROL_MASK) >> 7;
    const unsigned dst = (cnt_h & DQ_DS_DMA_DST_CONTROL_MASK) >> 5;
    if (src == 3u) { /* prohibited source address control */
        io->dma_refusals++;
        io->dma_refused = DQ_DS_DMA_REFUSED_SOURCE_CONTROL;
        return;
    }
    /* 0 increments, 1 decrements, 2 holds. 3 is increment (its reload half has
     * no meaning without repeat, which this immediate path does not model). */
    const int32_t src_step = src == 0u ? (int32_t)width
                             : (src == 1u ? -(int32_t)width : 0);
    const int32_t dst_step = dst == 0u ? (int32_t)width
                             : (dst == 1u ? -(int32_t)width : 0);

    for (uint32_t i = 0; i < count; i++) {
        uint32_t value = 0;
        if (!io->dma_read(io->dma_context, sad, width, &value)) {
            io->dma_refusals++;
            io->dma_refused = DQ_DS_DMA_REFUSED_ACCESS;
            io->dma_refused_addr = sad;
            io->dma_refused_write = false;
            return;
        }
        if (!io->dma_write(io->dma_context, dad, width, value)) {
            io->dma_refusals++;
            io->dma_refused = DQ_DS_DMA_REFUSED_ACCESS;
            io->dma_refused_addr = dad;
            io->dma_refused_write = true;
            return;
        }
        io->dma_units++;
        sad += (uint32_t)src_step;
        dad += (uint32_t)dst_step;
    }
    dma_store16(regs + 10, (uint16_t)(cnt_h & ~DQ_DS_DMA_ENABLE));
    io->dma_transfers++;
}

static void reg_dma_write(void *context, uint32_t address, uint32_t value,
                          unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    uint32_t off = 0;
    if (!dma_offset(address, &off)) {
        return;
    }
    const unsigned channel = off / DQ_DS_DMA_CHANNEL_SIZE;
    /* Enable is bit 15 of CNT_H, i.e. bit 7 of its high byte at +11. */
    const bool was_enabled =
        (io->dma_regs[channel * DQ_DS_DMA_CHANNEL_SIZE + 11u] & 0x80u) != 0u;
    for (unsigned i = 0; i < width; i++) {
        io->dma_regs[off + i] = (uint8_t)(value >> (8u * i));
    }
    const bool now_enabled =
        (io->dma_regs[channel * DQ_DS_DMA_CHANNEL_SIZE + 11u] & 0x80u) != 0u;
    if (!was_enabled && now_enabled) {
        dma_retire_immediate(io, channel);
    }
}

/* IE is the enabled-interrupt mask. guest_irq stores it and ANDs it with IF
 * under IME at the delivery point. */
static uint32_t reg_ie_read(void *context, uint32_t address, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return block_read(io->irq.ie, DQ_DS_REG_IE, address, width);
}

static void reg_ie_write(void *context, uint32_t address, uint32_t value,
                         unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    dq_guest_irq_write_ie(&io->irq,
                          block_write(io->irq.ie, DQ_DS_REG_IE, address, width,
                                      value));
}

/* IF holds the pending-request flags. guest_irq raises the timer bits on
 * overflow, so a read returns whatever is pending. A write is the hardware's
 * write-1-to-clear acknowledge: each 1 bit clears that flag, each 0 leaves it. */
static uint32_t reg_if_read(void *context, uint32_t address, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return block_read(dq_guest_irq_read_if(&io->irq), DQ_DS_REG_IF, address,
                       width);
}

static void reg_if_write(void *context, uint32_t address, uint32_t value,
                         unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->interrupt_acks++;
    dq_guest_irq_acknowledge(
        &io->irq, block_write(0u, DQ_DS_REG_IF, address, width, value));
}

/* IPC block: IPCSYNC (0x04000180), IPCFIFOCNT (0x04000184) and IPCFIFOSEND
 * (0x04000188), contiguous. The `ipc` module owns every bit; this file only
 * maps the bus contract (address + width) onto it, so the harness and the
 * runtime cannot disagree about IPC. Evidence for the sequence: the reset path
 * writes 0xC408 to 0x04000184 (`0x020CAD78`, `strh`) and then polls
 * 0x04000180 (`0x020CADA4`, `ldrh r0,[r3]` / `ands lr, r0, #15`).
 *
 * A read of IPCFIFOSEND is not defined by GBATEK (the port is write-only), so
 * it returns zero and is counted as an ordinary read; it is not given an
 * invented "last sent" behaviour. */
static uint32_t reg_ipc_read(void *context, uint32_t address, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    const uint32_t off = address - DQ_DS_REG_IPCSYNC;
    if (off == 0u) {
        uint32_t v = dq_ipc_read_sync(&io->ipc);
        if (width == 4u) v |= (uint32_t)dq_ipc_read_control(&io->ipc) << 16;
        return v;
    }
    if (off == 4u) return dq_ipc_read_control(&io->ipc);
    return 0u;
}

/* IPCFIFORECV (0x04100000) is the receive port: the ARM9 reads it to pop one
 * word the ARM7 sent. GBATEK defines it as 32-bit read-only; an empty FIFO
 * returns the last value (zero here, since this port has no peer) and sets the
 * empty bit in IPCFIFOCNT. Before CTR-213 the address was not routed at all, so
 * the guest's own poll stopped the reset path as `unmapped io`. */
static uint32_t reg_ipc_recv_read(void *context, uint32_t address,
                                  unsigned width) {
    (void)address;
    (void)width;
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    uint32_t value = 0u;
    (void)dq_ipc_read_recv(&io->ipc, &value);
    return value;
}

static void reg_ipc_write(void *context, uint32_t address, uint32_t value,
                          unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    const uint32_t off = address - DQ_DS_REG_IPCSYNC;
    if (off == 0u) {
        dq_ipc_write_sync(&io->ipc, (uint16_t)value);
        if (width == 4u) {
            dq_ipc_write_control(&io->ipc, (uint16_t)(value >> 16));
        }
        return;
    }
    if (off == 4u) {
        dq_ipc_write_control(&io->ipc, (uint16_t)value);
        return;
    }
    if (off == 8u) {
        const uint32_t before = io->ipc.recv_count;
        dq_ipc_write_send(&io->ipc, value);
        /* The receive FIFO becoming non-empty is a hardware event: IF latches
         * whether or not IE enables it. Which source bit that is comes from
         * the ARM9's own SDK, IRQ_MASK_FIFO_RECEIVE_NOT_EMPTY = 1 << 18. */
        if (before == 0u && io->ipc.recv_count != 0u) {
            dq_guest_irq_raise(&io->irq, DQ_GUEST_IF_IPC_RECEIVE);
        }
    }
}

/* VRAMCNT_A..H: eight one-byte bank-control registers at 0x04000240..47.
 * The video init after DISPCNTSUB writes VRAMCNT_H as a byte (0x020C9C04), and
 * this model stores what was written so a later read sees it. Nothing reads
 * these bits back here and no bank mapping is implied: a value of 0x82 does
 * not make VRAM appear at 0x06000000 in this runtime. Widths 1, 2 and 4 are
 * all lane writes into the same 8-byte block, the way the bus would deliver
 * them to real hardware. */
static uint32_t reg_vramcnt_read(void *context, uint32_t address,
                                 unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    const uint32_t index = (address - DQ_DS_REG_VRAMCNT) >> 2u;
    const uint32_t base = DQ_DS_REG_VRAMCNT + (index << 2u);
    return block_read(io->vramcnt[index], base, address, width);
}

static void reg_vramcnt_write(void *context, uint32_t address, uint32_t value,
                              unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    const uint32_t index = (address - DQ_DS_REG_VRAMCNT) >> 2u;
    const uint32_t base = DQ_DS_REG_VRAMCNT + (index << 2u);
    io->vramcnt[index] =
        block_write(io->vramcnt[index], base, address, width, value);
}

/* POSTFLG (0x04000300), one byte. Bit 0 is the post-boot flag and latches
 * when written set; bit 1 is the DSi-mode bit GBATEK says is read/writeable
 * on the NDS9; bits 2-7 are documented "not used (always zero)" and read
 * zero however the store was sized. A read returns the stored byte, so a guest
 * that saw the boot flag stays seeing it until a reset. See
 * include/dqix3ds/ds_mmio.h for the guest instructions and the direct-boot
 * comparison (melonDS, ndsrecomp) behind the seeded value. */
static uint32_t reg_postflg_read(void *context, uint32_t address,
                                 unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    (void)width;
    io->reads++;
    if (address == DQ_DS_REG_POSTFLG) return io->postflg;
    /* HALTCNT is write-only in GBATEK; it has no readable value here. */
    return 0u;
}

static void reg_postflg_write(void *context, uint32_t address, uint32_t value,
                              unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    (void)width;
    io->writes++;
    if (address != DQ_DS_REG_POSTFLG) {
        /* HALTCNT: a write would halt the CPU. Nothing stores it. */
        return;
    }
    /* Bit 0 cannot be cleared once set, bit 1 stores, 2-7 read zero. */
    io->postflg = (uint8_t)((io->postflg | (value & DQ_DS_POSTFLG_BOOT_COMPLETE)) |
                            (value & DQ_DS_POSTFLG_DSI_BIT));
}

typedef struct ds_register_name {
    uint32_t address;
    uint32_t size;
    const char *name;
} ds_register_name;

/* Address order, every entry is a register this file models, and `size` is the
 * region width the bus was given: VCOUNT is two bytes, so a name lookup at
 * 0x04000008 must not answer "VCOUNT". */
static const ds_register_name DS_REGISTERS[] = {
    {DQ_DS_REG_VRAMCNT, DQ_DS_VRAMCNT_SIZE, "VRAMCNT"},
    {DQ_DS_REG_POSTFLG, DQ_DS_POSTFLG_SIZE, "POSTFLG"},
    {DQ_DS_REG_DISPCNT, 4u, "DISPCNT"},
    {DQ_DS_REG_VCOUNT, 2u, "VCOUNT"},
    {DQ_DS_REG_DMA0, 12u, "DMA0"},
    {DQ_DS_REG_DMA1, 12u, "DMA1"},
    {DQ_DS_REG_DMA2, 12u, "DMA2"},
    {DQ_DS_REG_DMA3, 12u, "DMA3"},
    {DQ_DS_REG_TIMER0_COUNT, 4u, "TIMER0"},
    {DQ_DS_REG_EXMEMCNT, 2u, "EXMEMCNT"},
    {DQ_DS_REG_IPCSYNC, 2u, "IPCSYNC"},
    {DQ_DS_REG_IPCFIFOCNT, 2u, "IPCFIFOCNT"},
    {DQ_DS_REG_IPCFIFOSEND, 4u, "IPCFIFOSEND"},
    {DQ_IPC_RECV, 4u, "IPCFIFORECV"},
    {DQ_DS_REG_IME, 4u, "IME"},
    {DQ_DS_REG_IE, 4u, "IE"},
    {DQ_DS_REG_IF, 4u, "IF"},
    {DQ_DS_REG_DISPCNTSUB, 4u, "DISPCNTSUB"},
};

const char *dq_ds_io_register_name(uint32_t address) {
    for (unsigned i = 0; i < sizeof DS_REGISTERS / sizeof DS_REGISTERS[0];
         i++) {
        const uint32_t base = DS_REGISTERS[i].address;
        if (address >= base && address < base + DS_REGISTERS[i].size) {
            return DS_REGISTERS[i].name;
        }
    }
    return NULL;
}

const char *dq_ds_io_named_list(void) {
    return "IPCSYNC,IPCFIFOCNT,IPCFIFOSEND,DISPCNT,VCOUNT,TIMER0,EXMEMCNT,IME,"
           "IE,IF,DISPCNTSUB,DMA0,DMA1,DMA2,DMA3,VRAMCNT,POSTFLG";
}

/* Nothing in the ARM9 I/O page is refused by name any more: every register the
 * map lists is modeled here or routed to a model (guest_irq for the timers and
 * interrupt controller, ipc for the IPC block). The function stays so callers
 * do not special-case the empty result, and a future unmodeled register can be
 * added back without changing the API. */
const char *dq_ds_io_refused_name(uint32_t address) {
    (void)address;
    return NULL;
}

const char *dq_ds_dma_refusal_name(dq_ds_dma_refusal reason) {
    switch (reason) {
        case DQ_DS_DMA_REFUSED_NONE: return "none";
        case DQ_DS_DMA_REFUSED_START_MODE: return "start-mode";
        case DQ_DS_DMA_REFUSED_IRQ_ON_END: return "irq-on-end";
        case DQ_DS_DMA_REFUSED_NO_MEMORY: return "no-memory";
        case DQ_DS_DMA_REFUSED_ZERO_LENGTH: return "zero-length";
        case DQ_DS_DMA_REFUSED_MISALIGNED: return "misaligned";
        case DQ_DS_DMA_REFUSED_SOURCE_CONTROL: return "source-control";
        case DQ_DS_DMA_REFUSED_ACCESS: return "access";
    }
    return "unknown";
}

void dq_ds_io_set_dma_memory(dq_ds_io *io, dq_ds_dma_read_fn read,
                             dq_ds_dma_write_fn write, void *context) {
    if (io) {
        io->dma_read = read;
        io->dma_write = write;
        io->dma_context = context;
    }
}

void dq_ds_io_set_postflag(dq_ds_io *io, uint8_t value) {
    if (io) {
        io->postflg = (uint8_t)((io->postflg | (value & DQ_DS_POSTFLG_BOOT_COMPLETE)) |
                                (value & DQ_DS_POSTFLG_DSI_BIT));
    }
}

void dq_ds_io_init(dq_ds_io *io) {
    if (io) {
        memset(io, 0, sizeof *io);
        dq_guest_irq_init(&io->irq);
        dq_ipc_init(&io->ipc);
    }
}

void dq_ds_io_advance(dq_ds_io *io, uint32_t guest_cycles) {
    if (io) {
        dq_guest_irq_advance(&io->irq, guest_cycles);
    }
}

dq_guest_irq_step_info dq_ds_io_step(dq_ds_io *io, uint32_t guest_cycles,
                                     bool cpsr_i) {
    dq_guest_irq_step_info info = {0u, 0u, false};
    if (!io) {
        return info;
    }
    info = dq_guest_irq_step(&io->irq, guest_cycles, cpsr_i);
    if (info.deliverable) {
        /* The request is real and unmasked. Entering the exception is G1's job
         * (docs/re/M2_IRQ_AUDIT.md); this records the decision only, and the
         * caller still owns the acknowledge. */
        io->deliveries++;
        io->last_source = info.source;
        io->last_vector = DQ_GUEST_IRQ_VECTOR;
    }
    return info;
}

/* The one region table. `dq_ds_io_attach` hands it to the bus, and
 * `dq_ds_io_read/write` dispatch through the same entries, so a host consumer
 * that owns its own I/O page cannot drift from the attached model. */
static unsigned build_regions(dq_ds_io *io,
                              dq_bus_io_region *out) {
    const dq_bus_io_region regions[DQ_DS_IO_REGION_COUNT] = {
        {DQ_DS_REG_IPCSYNC, DQ_DS_REG_IPC_SIZE, reg_ipc_read, reg_ipc_write, io},
        {DQ_IPC_RECV, 4u, reg_ipc_recv_read, NULL, io},
        {DQ_DS_REG_DISPCNT, 4u, reg_dispcnt_read, reg_dispcnt_write, io},
        {DQ_DS_REG_DISPSTAT, 2u, reg_dispstat_read, reg_dispstat_write, io},
        {DQ_DS_REG_VCOUNT, 2u, reg_vcount_read, reg_vcount_write, io},
        {DQ_DS_REG_DISPCNTSUB, 4u, reg_dispcntsub_read, reg_dispcntsub_write,
         io},
        {DQ_DS_REG_IME, 4u, reg_ime_read, reg_ime_write, io},
        {DQ_DS_REG_EXMEMCNT, 2u, reg_exmemcnt_read, reg_exmemcnt_write, io},
        {DQ_DS_REG_TIMER0_COUNT, 4u, reg_timer0_read, reg_timer0_write, io},
        {DQ_DS_REG_IE, 4u, reg_ie_read, reg_ie_write, io},
        {DQ_DS_REG_IF, 4u, reg_if_read, reg_if_write, io},
        {DQ_DS_REG_DMA0, DQ_DS_DMA_SIZE, reg_dma_read, reg_dma_write, io},
        {DQ_DS_REG_VRAMCNT, DQ_DS_VRAMCNT_SIZE, reg_vramcnt_read,
         reg_vramcnt_write, io},
        {DQ_DS_REG_POSTFLG, DQ_DS_POSTFLG_SIZE, reg_postflg_read,
         reg_postflg_write, io},
    };
    memcpy(out, regions, sizeof regions);
    return DQ_DS_IO_REGION_COUNT;
}

static const dq_bus_io_region *region_for(dq_ds_io *io, uint32_t address,
                                          dq_bus_io_region *scratch) {
    const unsigned count = build_regions(io, scratch);
    for (unsigned i = 0; i < count; i++) {
        if (address >= scratch[i].base &&
            address < scratch[i].base + scratch[i].size) {
            return &scratch[i];
        }
    }
    return NULL;
}

bool dq_ds_io_read(dq_ds_io *io, uint32_t address, unsigned width,
                   uint32_t *value) {
    if (!io || !value) {
        return false;
    }
    dq_bus_io_region scratch[DQ_DS_IO_REGION_COUNT];
    const dq_bus_io_region *region = region_for(io, address, scratch);
    if (!region || !region->read ||
        (width != 1u && width != 2u && width != 4u)) {
        return false;
    }
    *value = region->read(region->context, address, width);
    return true;
}

bool dq_ds_io_write(dq_ds_io *io, uint32_t address, unsigned width,
                    uint32_t value) {
    if (!io) {
        return false;
    }
    dq_bus_io_region scratch[DQ_DS_IO_REGION_COUNT];
    const dq_bus_io_region *region = region_for(io, address, scratch);
    if (!region || !region->write ||
        (width != 1u && width != 2u && width != 4u)) {
        return false;
    }
    region->write(region->context, address, value, width);
    return true;
}

unsigned dq_ds_io_attach(dq_ds_io *io, dq_bus *bus) {
    if (!io || !bus) {
        return 0;
    }
    dq_bus_io_region regions[DQ_DS_IO_REGION_COUNT];
    const unsigned count = build_regions(io, regions);
    unsigned attached = 0;
    for (unsigned i = 0; i < count; i++) {
        if (!dq_bus_attach_io(bus, &regions[i])) {
            break;
        }
        attached++;
    }
    return attached;
}
