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

typedef struct ds_register_name {
    uint32_t address;
    uint32_t size;
    const char *name;
} ds_register_name;

/* Address order, every entry is a register this file models, and `size` is the
 * region width the bus was given: VCOUNT is two bytes, so a name lookup at
 * 0x04000008 must not answer "VCOUNT". */
static const ds_register_name DS_REGISTERS[] = {
    {DQ_DS_REG_DISPCNT, 4u, "DISPCNT"},
    {DQ_DS_REG_VCOUNT, 2u, "VCOUNT"},
    {DQ_DS_REG_TIMER0_COUNT, 4u, "TIMER0"},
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
    return "DISPCNT,VCOUNT,TIMER0,IME,IE,IF,DISPCNTSUB";
}

/* The IPC registers: named by the map, refused by this model. The evidence is
 * the reset path itself - ZeroInitializeIPCCommandHandling (0x020CAD24)
 * writes 0xC408 to the halfword at 0x04000184 (0x020CAD78) and then polls the
 * halfword at 0x04000180 for the peer's nibble (0x020CADA4 `ldrh r0,[r3]`,
 * `ands lr, r0, #15`). That is FIFO control followed by a synchronise read,
 * which is the map's IPCFIFOCNT then IPCSYNC - not IPCSYNC at 0x04000184.
 *
 * They stay unmodeled on purpose: the peer is a timing wait, so answering the
 * FIFO or the nibble would only move the stop into a poll that never gets an
 * answer. Naming them keeps the refusal honest without claiming the device.
 * 0x04000188 is the send FIFO (a write-only port); the receive port is at
 * 0x04100000, outside this page. */
static const ds_register_name DS_REFUSED_REGISTERS[] = {
    {0x04000180u, 2u, "IPCSYNC"},
    {0x04000184u, 2u, "IPCFIFOCNT"},
    {0x04000188u, 4u, "IPCFIFOSEND"},
};

const char *dq_ds_io_refused_name(uint32_t address) {
    for (unsigned i = 0;
         i < sizeof DS_REFUSED_REGISTERS / sizeof DS_REFUSED_REGISTERS[0];
         i++) {
        const uint32_t base = DS_REFUSED_REGISTERS[i].address;
        if (address >= base && address < base + DS_REFUSED_REGISTERS[i].size) {
            return DS_REFUSED_REGISTERS[i].name;
        }
    }
    return NULL;
}

void dq_ds_io_init(dq_ds_io *io) {
    if (io) {
        memset(io, 0, sizeof *io);
        dq_guest_irq_init(&io->irq);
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

unsigned dq_ds_io_attach(dq_ds_io *io, dq_bus *bus) {
    if (!io || !bus) {
        return 0;
    }
    const dq_bus_io_region regions[DQ_DS_IO_REGION_COUNT] = {
        {DQ_DS_REG_DISPCNT, 4u, reg_dispcnt_read, reg_dispcnt_write, io},
        {DQ_DS_REG_VCOUNT, 2u, reg_vcount_read, reg_vcount_write, io},
        {DQ_DS_REG_DISPCNTSUB, 4u, reg_dispcntsub_read, reg_dispcntsub_write,
         io},
        {DQ_DS_REG_IME, 4u, reg_ime_read, reg_ime_write, io},
        {DQ_DS_REG_TIMER0_COUNT, 4u, reg_timer0_read, reg_timer0_write, io},
        {DQ_DS_REG_IE, 4u, reg_ie_read, reg_ie_write, io},
        {DQ_DS_REG_IF, 4u, reg_if_read, reg_if_write, io},
    };

    unsigned attached = 0;
    for (unsigned i = 0; i < DQ_DS_IO_REGION_COUNT; i++) {
        if (!dq_bus_attach_io(bus, &regions[i])) {
            break;
        }
        attached++;
    }
    return attached;
}
