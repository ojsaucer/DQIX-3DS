#include "dqix3ds/game_runtime.h"

/* CTR-247: the bus I/O table must hold every region this init attaches — ds_io
 * (13), the card and BIOS9 windows (2) and VRAM (2) — or a later attach is
 * refused and init fails at "vram", which is exactly what the console report
 * named on build 22e50d2 with the old 16-entry table. */
_Static_assert(DQ_BUS_MAX_IO_REGIONS >=
                   DQ_DS_IO_REGION_COUNT + DQ_DS_VRAM_REGION_COUNT + 3u,
               "bus I/O table must hold the device's own regions");
#include "dqix3ds/anim_speed.h"
#include "dqix3ds/rom_window.h"
#include "dqix3ds/cp15_guest.h"
#include "dqix3ds/runtime_abi.h"

#include <string.h>

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/ds_vram.h"
#include "dqix3ds/ipc.h"
#include "dqix3ds/nds_math.h"

/* The generated-code ABI object. The symbol name is load-bearing: a generated
 * bank declares `extern ArmCpuState g_cpu;` (C++ linkage for a C symbol of the
 * same name), and this definition must resolve it. `dq_guest_cpu` is
 * byte-for-byte `ArmCpuState`; include/dqix3ds/cpu_abi.h asserts that against
 * the real generated header, and include/dqix3ds/guest_cpu.h asserts the size
 * and offsets here. No other translation unit in the application may define
 * `g_cpu`; see the header's link rule. */
dq_guest_cpu g_cpu;

static uint8_t g_game_ram[DQ_GAME_RAM_SIZE];
static uint8_t g_game_dtcm[DQ_GAME_DTCM_SIZE];
static uint8_t g_game_itcm[DQ_GAME_ITCM_SIZE];
static dq_bus g_game_bus;
static dq_ds_io g_game_io;
static dq_ds_vram g_game_vram;
/* The ARM9 divider/square-root block at 0x04000280 (CTR-250). CTR-249's stop at
 * func_020cd594 is a function whose first real reads are DIV_NUMER/DIV_DENOM
 * (0x04000290) and DIVCNT (0x04000280), so the modeled block must be on the bus
 * or the dispatch miss becomes a bus fault one instruction later. */
static dq_nds_math g_game_math;
static dq_runtime g_game_runtime;
static bool g_game_ready;
/* Which init step refused, for the console report (CTR-245). Before this the
 * document had no way to distinguish "init failed" from "no bank linked",
 * because every dependent section is simply omitted. */
static const char *g_game_init_refused;

const char *dq_game_runtime_init_reason(void) {
    return g_game_init_refused != NULL ? g_game_init_refused : "ok";
}
/* Registered before init so every bus build (including a reset-triggered one)
 * carries the card window. Owned by the caller. */
static dq_rom_window *s_card;
static dq_rom_window *s_bios9;
/* Attach outcomes (CTR-248). Both results used to be discarded, so a present
 * window the bus refused read exactly like a window that was never opened —
 * the same silence that hid the VRAM refusal until the report named it. */
static bool s_card_attached;
static bool s_bios9_attached;

/* The math block's region is exactly the modeled window, so a read inside it
 * always resolves; the guard only keeps a caller outside the block from
 * reading uninitialized memory. */
static uint32_t game_math_read(void *context, uint32_t address, unsigned width) {
    dq_nds_math *math = (dq_nds_math *)context;
    uint32_t value = 0u;
    if ((address - DQ_NDS_MATH_BASE) >= DQ_NDS_MATH_SIZE) {
        return 0u;
    }
    (void)dq_nds_math_read(math, address, width, &value);
    return value;
}

static void game_math_write(void *context, uint32_t address, uint32_t value,
                            unsigned width) {
    dq_nds_math *math = (dq_nds_math *)context;
    if ((address - DQ_NDS_MATH_BASE) >= DQ_NDS_MATH_SIZE) {
        return;
    }
    (void)dq_nds_math_write(math, address, width, value);
}

/* True when there was nothing to attach, so init can tell "no window" from
 * "window refused". A refusal of a present window becomes the init reason
 * ("card-window" / "bios9-window"), which the report already carries. */
static bool attach_window(dq_rom_window *window, const char *name,
                          bool *attached) {
    *attached = false;
    if (window == NULL) {
        return true;
    }
    if (!dq_rom_window_attach_bus(window, &g_game_bus)) {
        g_game_init_refused = name;
        return false;
    }
    *attached = true;
    return true;
}

static bool attach_registered_windows(void) {
    /* Both are attempted: one refusal must not hide the other's outcome. */
    const bool card_ok = attach_window(s_card, "card-window", &s_card_attached);
    const bool bios_ok =
        attach_window(s_bios9, "bios9-window", &s_bios9_attached);
    return card_ok && bios_ok;
}

bool dq_game_runtime_card_attached(void) { return s_card_attached; }

bool dq_game_runtime_bios9_attached(void) { return s_bios9_attached; }

void dq_game_runtime_set_card(dq_rom_window *card) {
    s_card = card;
    s_card_attached = false;
    /* A caller may register after init (the console opens the ROM before the
     * first guest step but after system init), so attach to the bus that already
     * exists instead of waiting for an init that will not happen again. A
     * refusal here still names itself, so an absent window says why. */
    if (card != NULL && g_game_ready) {
        (void)attach_window(card, "card-window", &s_card_attached);
    }
}

void dq_game_runtime_set_bios9(dq_rom_window *bios9) {
    s_bios9 = bios9;
    s_bios9_attached = false;
    if (bios9 != NULL && g_game_ready) {
        (void)attach_window(bios9, "bios9-window", &s_bios9_attached);
    }
}
static uint32_t g_irq_entries; /* IRQ exceptions entered since init/reset */
/* Verdict of the most recent delivery attempt. DQ_GUEST_IRQ_ENTERED means the
 * last attempt entered; any other value is why it did not (CTR-254). */
static dq_guest_irq_entry_result g_irq_verdict = DQ_GUEST_IRQ_ENTERED;
/* Experimental and off unless a caller configures it: the animation-delta scale
 * from docs/re/OVERLAY_025_ANIMATION.md (Hook A). Zeroed address and identity
 * factor are the byte-identical path. */
static dq_anim_speed g_anim_speed;

/* Immediate DMA copies through this bus, with the register file excluded: a
 * transfer that targeted a device would re-enter the handler that started it.
 * The reset path's copies are memory-to-memory, so a refusal here is a named
 * gap, not a silent one. */
static bool game_dma_read(void *context, uint32_t address, unsigned width,
                          uint32_t *value) {
    if ((address - DQ_DS_IO_BASE) < DQ_DS_IO_SIZE) {
        return false;
    }
    dq_bus *bus = (dq_bus *)context;
    if (width == 4u) {
        return dq_bus_read32(bus, address, value);
    }
    if (width == 2u) {
        uint16_t half = 0u;
        if (!dq_bus_read16(bus, address, &half)) {
            return false;
        }
        *value = half;
        return true;
    }
    return false;
}

static bool game_dma_write(void *context, uint32_t address, unsigned width,
                           uint32_t value) {
    if ((address - DQ_DS_IO_BASE) < DQ_DS_IO_SIZE) {
        return false;
    }
    dq_bus *bus = (dq_bus *)context;
    if (width == 4u) {
        return dq_bus_write32(bus, address, value);
    }
    if (width == 2u) {
        return dq_bus_write16(bus, address, (uint16_t)value);
    }
    return false;
}

/* One mirror, because it is the one the startup proves: its stacks live there.
 * The other DS mirrors stay unmapped until something needs them. */

bool dq_game_runtime_init(void) {
    if (g_game_ready) {
        return true;
    }
    g_game_init_refused = NULL;

    /* A zeroed guest window is part of the reset contract: unmapped game bytes
     * must read as zero rather than as whatever the host heap held. */
    memset(g_game_ram, 0, sizeof g_game_ram);

    /* The ITCM is a separate array, so it is zeroed on its own rather than
     * inheriting main RAM's bytes. */
    memset(g_game_itcm, 0, sizeof g_game_itcm);

    /* The DTCM is separate too: the guest's crt0 writes the interrupt handler
     * pointer into it, and the IRQ entry reads that word back (CTR-254). */
    memset(g_game_dtcm, 0, sizeof g_game_dtcm);

    if (!dq_bus_init(&g_game_bus, g_game_ram, sizeof g_game_ram,
                     DQ_GAME_RAM_BASE)) {
        g_game_init_refused = "bus";
        return false;
    }
    /* The DS maps main RAM at 0x02400000 too, and the ARM9's DTCM sits at
     * 0x027E0000 inside that mirror's range: the TCM owns those 16 KiB, so the
     * mirror is attached in two pieces around the hole instead of claiming
     * bytes another device answers for (CTR-254, GBATEK "DS Memory Map"). */
    const uint32_t mirror_hole = DQ_GAME_DTCM_BASE;
    const uint32_t mirror_hi = DQ_GAME_DTCM_BASE + DQ_GAME_DTCM_SIZE;
    const uint32_t mirror_end = DQ_GAME_RAM_MIRROR_0 + DQ_GAME_RAM_SIZE;
    if (!dq_bus_attach_ram_alias(&g_game_bus, DQ_GAME_RAM_MIRROR_0,
                                 mirror_hole - DQ_GAME_RAM_MIRROR_0, 0u)) {
        g_game_init_refused = "ram-alias";
        return false;
    }
    if (!dq_bus_attach_ram_alias(&g_game_bus, mirror_hi, mirror_end - mirror_hi,
                                 mirror_hi - DQ_GAME_RAM_MIRROR_0)) {
        g_game_init_refused = "ram-alias-hi";
        return false;
    }
    if (!dq_bus_attach_ram_window(&g_game_bus, g_game_itcm,
                                  sizeof g_game_itcm, DQ_GAME_ITCM_BASE)) {
        g_game_init_refused = "itcm";
        return false;
    }
    if (!dq_bus_attach_ram_window(&g_game_bus, g_game_dtcm,
                                  sizeof g_game_dtcm, DQ_GAME_DTCM_BASE)) {
        g_game_init_refused = "dtcm";
        return false;
    }
    /* The guest talks to an ARM946E-S CP15. The model is the guest's register
     * file; it never touches the physical ARM11 configuration. */
    static dq_guest_cp15 s_guest_cp15;
    dq_guest_cp15_init(&s_guest_cp15);
    dq_guest_cp15_install(&s_guest_cp15);

    dq_ds_io_init(&g_game_io);
    /* The reset path echoes one IPC nibble and waits for the partner to change
     * it (0x020CADA4..0x020CADEC); every console report since 046dd16 stops at
     * 0x020CADD8 inside that wait. CTR-243 measured the consequence: with both
     * the card (268,435,456 B) and BIOS9 (4,096 B) windows present, the guest
     * read neither, because the wait can never be satisfied without a partner.
     * The partner is not invented here -- ipc.c already models the ARM7
     * firmware's own first send (`mov r5,#8` at 0x02386bdc) and its advances,
     * and tests/test_ipc.c pins that contract; the device path now enables it. */
    dq_ipc_enable_peer(&g_game_io.ipc);
    dq_ds_io_set_dma_memory(&g_game_io, game_dma_read, game_dma_write,
                            &g_game_bus);
    if (dq_ds_io_attach(&g_game_io, &g_game_bus) != DQ_DS_IO_REGION_COUNT) {
        g_game_init_refused = "ds-io";
        return false;
    }
    /* The card and BIOS windows, when a caller registered them before init. The
     * reset path's card-header DMA is refused and the guest spins on the channel
     * without the card (CTR-205); with it, the same path runs on to the BIOS read
     * at 0xFFFF0020 (CTR-207). A refused attach is a named init failure
     * ("card-window" / "bios9-window"), never a silently zero-filled window. */
    if (!attach_registered_windows()) {
        return false;
    }
    dq_ds_vram_init(&g_game_vram);
    dq_nds_math_reset(&g_game_math);
    dq_bus_io_region math_region;
    memset(&math_region, 0, sizeof math_region);
    math_region.base = DQ_NDS_MATH_BASE;
    math_region.size = DQ_NDS_MATH_SIZE;
    math_region.read = game_math_read;
    math_region.write = game_math_write;
    math_region.context = &g_game_math;
    if (!dq_bus_attach_io(&g_game_bus, &math_region)) {
        g_game_init_refused = "math";
        return false;
    }
    if (dq_ds_vram_attach(&g_game_vram, &g_game_bus) != DQ_DS_VRAM_REGION_COUNT) {
        /* Both VRAM blocks or nothing: a half-attached pair grew the report's
         * "vram" refusal on hardware (CTR-247). */
        g_game_init_refused = "vram";
        return false;
    }
    /* There is no ARM7 in this port, but the ARM7's IPC command-handler
     * registration is not a register: it is a shared main-RAM write that sets
     * bits 0x0C and 0x0D of 0x027FFF8C. Without it the guest spins forever in
     * `func_020c983c` (0x020C9864, handler 12) and in `func_020d15fc`
     * (0x020D1634, handler 13). Supplying only that documented word keeps the
     * guest's own side-0 bookkeeping its business; see include/dqix3ds/ipc.h
     * for the instruction evidence. */
    if (!dq_bus_write32(&g_game_bus, DQ_IPC_SIDE_MASK1_ADDR,
                        dq_ipc_peer_command_mask())) {
        g_game_init_refused = "ipc-mask";
        return false;
    }
    /* POSTFLG: the port jumps straight to the ARM9 entry the way a direct
     * boot does, so the boot is already complete when the guest runs. Bit 0
     * latches, so the guest's own read at 0x020D16D4 sees a completed boot
     * and does not take its early exit. See include/dqix3ds/ds_mmio.h for the
     * documentation and the melonDS/ndsrecomp direct-boot comparison. */
    dq_ds_io_set_postflag(&g_game_io, DQ_DS_POSTFLG_BOOT_COMPLETE);
    if (!dq_cpu_init(&g_cpu)) {
        g_game_init_refused = "cpu";
        return false;
    }
    (void)dq_anim_speed_configure(&g_anim_speed, 0u, DQ_ANIM_SPEED_IDENTITY);

    dq_guest_cpu *cpu = dq_cpu_bind(&g_cpu);
    if (!cpu) {
        g_game_init_refused = "bind";
        return false;
    }
    if (!dq_runtime_init(&g_game_runtime, cpu, &g_game_bus)) {
        g_game_init_refused = "runtime";
        return false;
    }
    g_game_ready = true;
    return true;
}

bool dq_game_runtime_is_ready(void) {
    return g_game_ready;
}

bool dq_game_runtime_reset(void) {
    if (!g_game_ready) {
        return false;
    }
    dq_runtime_reset(&g_game_runtime);
    dq_game_runtime_park_reset();
    dq_ds_io_init(&g_game_io);
    /* dq_ds_io_init clears the IPC block, so the partner is re-armed here for
     * the same reason the registration word below is re-written. */
    dq_ipc_enable_peer(&g_game_io.ipc);
    dq_ds_io_set_dma_memory(&g_game_io, game_dma_read, game_dma_write,
                            &g_game_bus);
    dq_ds_vram_init(&g_game_vram);
    /* The divider's inputs and derived answers are part of the reset contract:
     * a guest that reads DIV_RESULT after a reset must not see the previous
     * run's quotient. */
    dq_nds_math_reset(&g_game_math);
    /* Re-apply the peer's registration word after a reset, for the same reason
     * init writes it: the mask lives in guest RAM, which a reset does not
     * otherwise clear. */
    if (!dq_bus_write32(&g_game_bus, DQ_IPC_SIDE_MASK1_ADDR,
                        dq_ipc_peer_command_mask())) {
        return false;
    }
    g_irq_entries = 0u;
    g_irq_verdict = DQ_GUEST_IRQ_ENTERED;
    return dq_cpu_is_initialized(&g_cpu);
}

bool dq_game_runtime_register_bank(const dq_generated_bank *bank) {
    if (!g_game_ready) {
        return false;
    }
    return dq_runtime_register_bank(&g_game_runtime, bank);
}

bool dq_game_runtime_unregister_bank(void) {
    if (!g_game_ready) {
        return false;
    }
    dq_runtime_unregister_bank(&g_game_runtime);
    return true;
}

bool dq_game_runtime_load_image(const void *bytes, size_t size) {
    if (!g_game_ready || !bytes || size == 0u) {
        return false;
    }
    if (size > sizeof g_game_ram) {
        return false;
    }
    memcpy(g_game_ram, bytes, size);
    return true;
}

bool dq_game_runtime_enter(uint32_t pc) {
    if (!g_game_ready) {
        return false;
    }
    return dq_runtime_enter(&g_game_runtime, pc);
}

/* G1 exception entry (docs/re/M2_IRQ_AUDIT.md), through the one implementation
 * the host harness also uses: `dq_guest_irq_enter` (CTR-254).
 *
 * The entry lands on the handler the guest itself installed — the word at
 * DTCM+0x3FFC that the crt0 writes (0x01FF8000, the ITCM dispatcher) — not on
 * the ARM9 vector at 0x18. On hardware the BIOS vector would push and jump
 * there, but nothing in this port executes BIOS code, so entering 0x18 could
 * only ever stop with `vector_unbanked`; the harness has entered the installed
 * handler directly since CTR-209, and the two halves now share that path.
 *
 * The entry refuses by name rather than fabricating a frame: masked CPSR.I,
 * IME, IE, a missing handler or a missing IRQ stack (CTR-210's firmware gap)
 * all leave the CPU untouched and are reported by
 * `dq_game_runtime_irq_refusal_reason`. The return half is the guest's own
 * `SUBS PC, LR, #4`, which `dq_guest_irq_leave` models for the generated
 * `runtime_exception_return`. */
static bool take_irq(void) {
    dq_guest_cpu *cpu = dq_cpu_bind(&g_cpu);
    if (!cpu) {
        return false;
    }
    /* The firmware supplies SP_irq before the game's entry point, and the reset
     * path reaches its first interrupt before the crt0's own stack block runs
     * (CTR-210/211). Seed the bank with the value that block would install,
     * derived from the guest's own constant word — never a chosen number. */
    if (cpu->banked_sp[DQ_CPU_BANK_IRQ] == 0u) {
        uint32_t base = 0u;
        if (dq_bus_read32(&g_game_bus, DQ_GUEST_IRQ_STACK_CONST_PTR, &base)) {
            cpu->banked_sp[DQ_CPU_BANK_IRQ] =
                dq_guest_irq_stack_from_constants(base);
        }
    }
    uint32_t handler = 0u;
    (void)dq_bus_read32(&g_game_bus, DQ_GUEST_IRQ_HANDLER_PTR, &handler);
    g_irq_verdict = dq_guest_irq_enter(&g_game_io.irq, cpu,
                                       cpu->r[15] & ~1u, handler);
    if (g_irq_verdict != DQ_GUEST_IRQ_ENTERED) {
        return false;
    }
    g_irq_entries++;
    return true;
}

/* True when some registered bank resolves `addr` in `thumb` state. A step only
 * enters generated code the bank actually owns: an unbanked PC is not a fault
 * in this runtime, it is just nothing to run yet (the reset entry, an unloaded
 * overlay), and recording a dispatch fault every frame would bury the real
 * ones. */
static bool bank_covers(const dq_runtime *rt, uint32_t addr, unsigned thumb) {
    for (unsigned i = 0; i < rt->bank_count; ++i) {
        const dq_generated_bank *bank = rt->banks[i];
        if (!bank || !bank->lookup) {
            continue;
        }
        void (*fn)(void) = NULL;
        if (bank->lookup(bank->context, addr, thumb, &fn) && fn != NULL) {
            return true;
        }
    }
    return false;
}

/* A park (CTR-281): a poll loop that re-enters the same PC step after step is
 * not progress. After DQ_PARK_SPINS identical entries the step stops executing
 * and only advances time, so a busy loop costs time instead of instructions.
 * It wakes when a VBlank, timer or FIFO raises an enabled request; the state is
 * exposed so the report can name the parked PC instead of a silent spin. */
#define DQ_PARK_SPINS 8u
static struct {
    uint32_t pc;
    unsigned repeats;
    bool parked;
    uint32_t parked_steps;
} g_park;

/* CTR-308: the counters the report reads, filled by the step below. They are
 * plain totals: nothing in the execution path reads them, so they cannot
 * change what the guest does. */
static struct {
    uint32_t steps;
    uint32_t parked_steps;
    uint32_t wait_steps;
} g_profile;

void dq_game_runtime_profile_state(dq_game_runtime_profile *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->steps = g_profile.steps;
    out->parked_steps = g_profile.parked_steps;
    out->wait_steps = g_profile.wait_steps;
    out->insns = (uint32_t)g_insn_count[0];
    out->dispatches = g_game_runtime.dispatches;
    out->reads = g_game_bus.read_count;
    out->writes = g_game_bus.write_count;
    out->faults = g_game_bus.fault_count;
}

void dq_game_runtime_park_state(dq_game_runtime_park *out) {
    if (out == NULL) {
        return;
    }
    out->parked = g_park.parked;
    out->pc = g_park.parked ? g_park.pc : 0u;
    out->steps = g_park.parked_steps;
    out->repeats = g_park.repeats;
    out->reason = g_park.parked ? "spin: same entry PC, no enabled request"
                                : "none";
}

void dq_game_runtime_park_reset(void) {
    g_park.pc = 0u;
    g_park.repeats = 0u;
    g_park.parked = false;
    g_park.parked_steps = 0u;
}

bool dq_game_runtime_step(uint32_t guest_cycles, dq_game_runtime_step_info *out) {
    if (out) {
        out->delivered = false;
        out->source = 0u;
        out->vector = 0u;
        out->executed = false;
        out->vector_unbanked = false;
        out->uncovered = false;
        out->insns = 0u;
        out->cycles = 0u;
    }
    if (!g_game_ready) {
        return false;
    }
    dq_guest_cpu *cpu = dq_cpu_bind(&g_cpu);
    if (!cpu) {
        return false;
    }

    /* The return half of the exception (CTR-215): the BIOS stub restores CPSR
     * and the interrupted bank once the guest reaches LR_irq, which entry set to
     * interrupted + 4. Without this the interrupted function ran in IRQ mode on
     * the IRQ stack and its own `pop {pc}` popped a zero. */
    (void)dq_guest_irq_leave(cpu);

    /* 0. An IntrWait halt (CTR-277). The guest asked the BIOS for a matching
     *    request and retires nothing until it arrives; time still passes, so a
     *    VBlank or timer raised here ends the wait. The BIOS clears IME for the
     *    duration, clears the matched IF bit when discard was asked, restores
     *    IME and returns to the instruction after the SWI. No exception entry
     *    is taken while halted, because the wait is what delivers the wake. */
    if (g_game_runtime.waiting) {
        g_profile.wait_steps++;
        dq_guest_irq_write_ime(&g_game_io.irq, 0u);
        (void)dq_ds_io_step(&g_game_io, guest_cycles, true);
        const uint32_t matched =
            dq_guest_irq_read_if(&g_game_io.irq) & g_game_runtime.wait_flags;
        if (out != NULL) {
            out->executed = true;
            out->cycles = guest_cycles;
        }
        if (matched != 0u) {
            if (g_game_runtime.wait_discard) {
                dq_guest_irq_acknowledge(&g_game_io.irq, matched);
            }
            const uint32_t resume_pc = g_game_runtime.wait_pc;
            dq_guest_irq_write_ime(&g_game_io.irq, 1u);
            g_game_runtime.waiting = false;
            g_game_runtime.wait_pc = 0u;
            g_game_runtime.wait_flags = 0u;
            g_game_runtime.wait_discard = false;
            (void)dq_cpu_set_reg(cpu, 15u, resume_pc);
        }
        return true;
    }

    /* 0c. A parked poll: advance time so a scheduled event can arrive, and
     *     retire nothing. Wake on an enabled request (VBlank, timer, FIFO). */
    if (g_park.parked) {
        g_profile.parked_steps++;
        (void)dq_ds_io_step(&g_game_io, guest_cycles, true);
        dq_game_runtime_irq_gate gate_now;
        dq_game_runtime_irq_gate_state(&gate_now);
        if ((gate_now.iflag & gate_now.ie) != 0u) {
            g_park.parked = false;
            g_park.repeats = 0u;
            g_park.pc = 0u;
        } else {
            g_park.parked_steps++;
            if (out != NULL) {
                out->cycles = guest_cycles;
            }
            return true;
        }
    }

    /* 1. One bounded generated slice, if the bank owns the current PC. The
     *    budget is the instruction count the runtime has already retired plus
     *    this step's allowance, because the bank's own yield check compares a
     *    cumulative counter. */
    g_profile.steps++;
    uint32_t advanced = guest_cycles;
    const uint32_t pc = cpu->r[15] & ~1u;
    const unsigned thumb = (cpu->cpsr & DQ_CPSR_T_BIT) != 0u ? 1u : 0u;
    /* Same entry PC again and again is a poll, not progress (CTR-281). */
    if (pc == g_park.pc) {
        g_park.repeats++;
        if (g_park.repeats >= DQ_PARK_SPINS) {
            g_park.parked = true;
            g_park.parked_steps = 0u;
        }
    } else {
        g_park.pc = pc;
        g_park.repeats = 0u;
    }
    const bool covered = bank_covers(&g_game_runtime, pc, thumb);
    if (!covered && out &&
        (cpu->cpsr & DQ_CPSR_MODE_MASK) == (uint32_t)DQ_CPU_MODE_IRQ) {
        /* The guest is in IRQ mode at a handler no bank owns, so nothing can
         * run it. Silence here would look like "the handler ran and did
         * nothing"; name it instead (header: vector_unbanked). */
        out->vector_unbanked = true;
    }
    if (guest_cycles != 0u && covered) {
        const uint32_t insn_before = (uint32_t)g_insn_count[0];
        const uint64_t cycles_before = g_runtime_cycles;
        /* One step never runs more than DQ_GUEST_MAX_SLICE_INSNS, so a step
         * cannot monopolise a frame; the loop takes more steps to catch up
         * (CTR-201, measured at 200 ms per slice before the cap). */
        const uint32_t slice = guest_cycles > DQ_GUEST_MAX_SLICE_INSNS
                                   ? DQ_GUEST_MAX_SLICE_INSNS
                                   : guest_cycles;
        dq_runtime_set_instruction_budget(&g_game_runtime, insn_before + slice);
        /* Exchange semantics from CPSR.T, not from R15 bit 0: the bank keeps
         * the guest PC in R15 with the mode in CPSR. */
        (void)dq_game_runtime_enter(thumb != 0u ? (pc | 1u) : pc);
        const uint32_t retired = (uint32_t)g_insn_count[0] - insn_before;
        const uint64_t ticked = g_runtime_cycles - cycles_before;
        if (ticked != 0u) {
            advanced = (uint32_t)ticked;
        }
        if (out) {
            out->executed = retired != 0u;
            out->insns = retired;
        }
    }
    if (out) {
        out->cycles = advanced;
        /* Nothing ran because no bank owns this PC. Named instead of silent
         * (CTR-271): an IRQ-mode stop says `vector_unbanked`, a normal stop
         * says `uncovered`, and a step that ran a slice says neither. */
        if (!covered && guest_cycles != 0u &&
            (cpu->cpsr & DQ_CPSR_MODE_MASK) != (uint32_t)DQ_CPU_MODE_IRQ) {
            out->uncovered = true;
        }
    }

    /* 2. Advance guest time by what elapsed, then 3. the delivery point. CPSR
     *    is read after the slice because the slice may have changed it. */
    const bool cpsr_i = (cpu->cpsr & DQ_CPSR_I_BIT) != 0u;
    const dq_guest_irq_step_info info =
        dq_ds_io_step(&g_game_io, advanced, cpsr_i);
    /* The experimental animation-delta scale, between the guest's steps. It is a
     * no-op unless a caller configured an address and a non-identity factor. */
    (void)dq_anim_speed_apply(&g_anim_speed, &g_game_bus);
    if (!info.deliverable || !take_irq()) {
        return true;
    }
    if (out) {
        out->delivered = true;
        out->source = info.source;
        /* The address the entry actually reached, so a report cannot claim a
         * vector the CPU was never sent to (CTR-254). */
        out->vector = cpu->r[15] & ~1u;
    }
    return true;
}

bool dq_game_runtime_set_animation_speed(uint32_t address, uint32_t factor) {
    return dq_anim_speed_configure(&g_anim_speed, address, factor);
}

bool dq_game_runtime_animation_speed_active(void) {
    return dq_anim_speed_is_active(&g_anim_speed);
}

bool dq_game_runtime_irq_acknowledge(uint32_t mask) {
    if (!g_game_ready) {
        return false;
    }
    dq_guest_irq_acknowledge(&g_game_io.irq, mask);
    return true;
}

const char *dq_game_runtime_irq_refusal_reason(void) {
    return dq_guest_irq_entry_name(g_irq_verdict);
}

uint32_t dq_game_runtime_irq_entries(void) {
    return g_irq_entries;
}

/* dq_game_runtime_enter_interpreted() and dq_game_runtime_interp() live in
 * src/core/reset_entry.c: a build that links this module and a generated bank
 * must stay free of interpreter symbols. */

dq_bus *dq_game_runtime_bus(void) {
    return g_game_ready ? &g_game_bus : NULL;
}

dq_guest_cpu *dq_game_runtime_cpu(void) {
    return g_game_ready ? &g_cpu : NULL;
}

dq_runtime *dq_game_runtime_state(void) {
    return g_game_ready ? &g_game_runtime : NULL;
}

void dq_game_runtime_vblank(void) {
    if (!g_game_ready) {
        return;
    }
    dq_ds_io_vblank(&g_game_io);
    /* A VBlank is a wake source for a parked poll: the count it may be waiting
     * on changed, so the loop gets to look again (CTR-281). Without this a
     * parked VCOUNT poll would never resume and the guest would stop early. */
    g_park.parked = false;
    g_park.repeats = 0u;
    g_park.pc = 0u;
}

void dq_game_runtime_irq_gate_state(dq_game_runtime_irq_gate *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    if (!g_game_ready) {
        return;
    }
    uint32_t value = 0u;
    if (dq_bus_read32(&g_game_bus, DQ_DS_REG_IME, &value)) {
        out->ime = value & 1u;
    }
    value = 0u;
    if (dq_bus_read32(&g_game_bus, DQ_DS_REG_IE, &value)) {
        out->ie = value;
    }
    value = 0u;
    if (dq_bus_read32(&g_game_bus, DQ_DS_REG_IF, &value)) {
        out->iflag = value;
    }
    value = 0u;
    if (dq_bus_read32(&g_game_bus, DQ_GUEST_IRQ_HANDLER_PTR, &value)) {
        out->handler = value;
    }
    out->i_masked = (g_cpu.cpsr & DQ_CPSR_I_BIT) != 0u ? 1u : 0u;
}

dq_ds_io *dq_game_runtime_io(void) {
    return g_game_ready ? &g_game_io : NULL;
}

dq_ds_vram *dq_game_runtime_vram(void) {
    return g_game_ready ? &g_game_vram : NULL;
}
