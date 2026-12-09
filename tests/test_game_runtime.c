/* Target-side game runtime tests. No generated bank and no game data: a
 * synthetic lookup callback stands in for the emitted dispatch table, so the
 * storage ownership, RAM window, reset contract and bank wiring are checked
 * here while tools/m2/replay.cpp covers real generated code. */
#include "harness.h"

#include "dqix3ds/rom_window.h"
#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/frame_clock.h"
#include "dqix3ds/game_runtime.h"
#include "dqix3ds/runtime_abi.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* The exported symbol a generated bank links against. Declaring it here is the
 * point of the test: the module must define exactly this object, not a wrapper
 * or a copy behind an accessor. */
extern dq_guest_cpu g_cpu;

static unsigned g_calls;

static void fake_entry(void) { g_calls++; }

static bool fake_lookup(void *context, uint32_t addr, unsigned thumb,
                        void (**out_fn)(void)) {
    (void)context;
    if (addr == 0x02000100u && thumb == 0u) {
        *out_fn = fake_entry;
        return true;
    }
    return false;
}

static const dq_generated_bank g_fake_bank = {
    "synthetic", fake_lookup, NULL, 1u,
};

/* Runs first: every entry point must refuse to work before init. */
TEST_CASE(test_game_runtime_rejects_before_init) {
    uint8_t image[4] = {1, 2, 3, 4};

    CHECK(!dq_game_runtime_is_ready());
    CHECK(dq_game_runtime_cpu() == NULL);
    CHECK(dq_game_runtime_bus() == NULL);
    CHECK(dq_game_runtime_state() == NULL);

    CHECK(!dq_game_runtime_reset());
    CHECK(!dq_game_runtime_register_bank(&g_fake_bank));
    CHECK(!dq_game_runtime_unregister_bank());
    CHECK(!dq_game_runtime_load_image(image, sizeof image));
    CHECK(!dq_game_runtime_enter(0x02000100u));
}

TEST_CASE(test_game_runtime_owns_one_cpu_object) {
    CHECK(dq_game_runtime_init());
    CHECK(dq_game_runtime_init()); /* idempotent: keeps the same storage */
    CHECK(dq_game_runtime_is_ready());

    /* One object, not a copy behind an accessor. */
    CHECK(dq_game_runtime_cpu() == &g_cpu);
    CHECK(dq_game_runtime_cpu() == dq_cpu_bind(&g_cpu));
    CHECK((void *)dq_game_runtime_cpu() == (void *)&g_cpu);

    /* The ABI the generated bank assumes, checked on the definition itself. */
    CHECK_EQ_INT(sizeof g_cpu, DQ_CPU_ABI_BYTES);
    CHECK_EQ_INT(sizeof g_cpu, 180u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, r), 0x00u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, cpsr), 0x40u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, banked_sp), 0x44u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, banked_lr), 0x5cu);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, banked_spsr), 0x74u);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, r8_12_user), 0x8cu);
    CHECK_EQ_INT(offsetof(dq_guest_cpu, r8_12_fiq), 0xa0u);

    /* The owned bus is the 4 MiB main-RAM window, its three DS mirrors, and the
     * DS I/O block the reset path needs. */
    dq_bus *bus = dq_game_runtime_bus();
    CHECK(bus != NULL);
    CHECK_EQ_INT(bus->ram_base, DQ_GAME_RAM_BASE);
    CHECK_EQ_INT(bus->ram_size, DQ_GAME_RAM_SIZE);
    CHECK_EQ_INT(bus->alias_count, DQ_GAME_RAM_MIRROR_ALIASES);
    CHECK_EQ_INT(bus->io_count, (int)(DQ_DS_IO_REGION_COUNT +
                                     DQ_DS_VRAM_REGION_COUNT + 1u));
    /* The DS I/O block (DMA in M2-204, VRAMCNT in M2-208, POSTFLG, IPCFIFORECV,
     * DISPSTAT in CTR-276), two VRAM windows and the divider block (CTR-250). */
    CHECK_EQ_INT(DQ_DS_IO_REGION_COUNT + DQ_DS_VRAM_REGION_COUNT + 1, 17);
    CHECK_EQ_INT(DQ_GAME_RAM_SIZE, 0x00400000u);
    CHECK_EQ_INT(DQ_GAME_RAM_BASE, 0x02000000u);
    CHECK_EQ_INT(DQ_GAME_RAM_MIRROR_COUNT, 1u);
    CHECK_EQ_INT(DQ_GAME_RAM_MIRROR_0 - DQ_GAME_RAM_BASE, DQ_GAME_RAM_SIZE);
}

/* The card window the reset path's DMA reads (CTR-206). Registered before init,
 * it becomes a read-only bus region at 0x08000000; without it the same access is
 * unmapped, which is the refusal the guest spins on. */
TEST_CASE(test_game_runtime_card_window) {
    static const uint8_t image[0x40] = {0x40u, 0x41u, 0x42u, 0x43u};
    dq_rom_window card;
    dq_rom_window_init(&card);
    CHECK(dq_rom_window_attach_memory(&card, DQ_ROM_CARD_BASE, image,
                                      sizeof image));
    dq_game_runtime_set_card(&card);
    CHECK(dq_game_runtime_init());

    dq_bus *bus = dq_game_runtime_bus();
    CHECK(bus != NULL);
    uint32_t word = 0u;
    CHECK(dq_bus_read32(bus, DQ_ROM_CARD_BASE, &word));
    CHECK_EQ_INT(word, 0x43424140u);
    CHECK_EQ_INT(card.reads, 1u);
    /* Past the image the region ends, so the access is unmapped, not zero. */
    CHECK(!dq_bus_read8(bus, DQ_ROM_CARD_BASE + 0x40u, (uint8_t *)&word));
    /* A write is refused: the image window is read-only. */
    CHECK(!dq_bus_write8(bus, DQ_ROM_CARD_BASE, 0x00u));

    /* The attach result is now recorded (CTR-248), so "present" and "on the
     * bus" are separately readable. */
    CHECK(dq_game_runtime_card_attached());

    /* Registering clears the pointer the next init uses; the region already on
     * this bus stays (the bus has no detach), which is why the absence case is
     * proved at the module level with its own bus rather than here. */
    dq_game_runtime_set_card(NULL);
    CHECK(!dq_game_runtime_card_attached());
}

/* CTR-250: func_020cd594's first real reads are the ARM9 divider block, so the
 * modeled divider must answer through the game bus, not only in its own test. */
TEST_CASE(test_game_runtime_math_block_is_on_the_bus) {
    dq_bus *bus = dq_game_runtime_bus();
    CHECK(bus != NULL);

    /* DIVCNT=0 (32/32 signed), NUMER=100, DENOM=7 -> quotient 14, remainder 2. */
    CHECK(dq_bus_write16(bus, 0x04000280u, 0u));
    CHECK(dq_bus_write32(bus, 0x04000290u, 100u));
    CHECK(dq_bus_write32(bus, 0x04000294u, 0u));
    CHECK(dq_bus_write32(bus, 0x04000298u, 7u));
    CHECK(dq_bus_write32(bus, 0x0400029Cu, 0u));
    uint32_t word = 0u;
    CHECK(dq_bus_read32(bus, 0x040002A0u, &word));
    CHECK_EQ_INT(word, 14u);
    CHECK(dq_bus_read32(bus, 0x040002A8u, &word));
    CHECK_EQ_INT(word, 2u);

    /* The block ends where the model says it does. */
    CHECK(!dq_bus_read32(bus, 0x040002C0u, &word));
}

static uint32_t blocker_read(void *context, uint32_t address, unsigned width) {
    (void)context;
    (void)address;
    (void)width;
    return 0u;
}

/* CTR-248: a present window the bus refuses must name itself. Before this both
 * attach results were discarded, so a lost card window read exactly like a
 * window that was never opened. */
TEST_CASE(test_game_runtime_names_a_refused_window) {
    static const uint8_t image[0x40] = {0x40u};
    dq_rom_window card;
    dq_rom_window_init(&card);
    CHECK(dq_rom_window_attach_memory(&card, DQ_ROM_CARD_BASE, image,
                                      sizeof image));
    CHECK(dq_game_runtime_init());

    /* Fill the bus's I/O table away from every mapped block, then register the
     * card: the attach has nowhere to go and must be reported as refused. */
    dq_bus *bus = dq_game_runtime_bus();
    while (bus->io_count < DQ_BUS_MAX_IO_REGIONS) {
        dq_bus_io_region region;
        memset(&region, 0, sizeof region);
        region.base = 0x05000000u + bus->io_count * 0x100u;
        region.size = 4u;
        region.read = blocker_read;
        CHECK(dq_bus_attach_io(bus, &region));
    }
    dq_game_runtime_set_card(&card);
    CHECK(!dq_game_runtime_card_attached());
    CHECK(strcmp(dq_game_runtime_init_reason(), "card-window") == 0);

    dq_game_runtime_set_card(NULL);
}

TEST_CASE(test_game_runtime_ds_bus_map) {
    dq_bus *bus = dq_game_runtime_bus();
    dq_ds_io *io = dq_game_runtime_io();
    dq_ds_vram *vram = dq_game_runtime_vram();
    CHECK(bus != NULL);
    CHECK(io != NULL);
    CHECK(vram != NULL);

    /* The ARM9 DTCM is its own 16 KiB at 0x027E0000 (GBATEK, "DS Memory Map"),
     * not a view of main RAM: the startup's Supervisor and IRQ stacks live in
     * it, and the crt0 stores the IRQ handler pointer at DTCM+0x3FFC. A write
     * there is visible only there (CTR-254). */
    uint32_t word = 0u;
    CHECK(dq_bus_write32(bus, DQ_GAME_DTCM_BASE + 0x3FC0u, 0x11223344u));
    CHECK(dq_bus_read32(bus, DQ_GAME_DTCM_BASE + 0x3FC0u, &word));
    CHECK_EQ_INT(word, 0x11223344u);
    /* The same offset in main RAM is different memory, not an alias of it. */
    CHECK(dq_bus_write32(bus, 0x023E3FC0u, 0x55667788u));
    CHECK(dq_bus_read32(bus, 0x023E3FC0u, &word));
    CHECK_EQ_INT(word, 0x55667788u);
    /* The handler word the IRQ entry reads back. */
    CHECK(dq_bus_write32(bus, DQ_GUEST_IRQ_HANDLER_PTR, 0x01FF8000u));
    CHECK(dq_bus_read32(bus, DQ_GUEST_IRQ_HANDLER_PTR, &word));
    CHECK_EQ_INT(word, 0x01FF8000u);
    /* Below the TCM the 0x02400000 mirror is still an alias of main RAM. */
    CHECK(dq_bus_write32(bus, DQ_GAME_RAM_MIRROR_0 + 0x1000u, 0xCAFEBABEu));
    CHECK(dq_bus_read32(bus, DQ_GAME_RAM_BASE + 0x1000u, &word));
    CHECK_EQ_INT(word, 0xCAFEBABEu);

    /* The whole 4 MiB is reachable through the one modeled mirror. */
    CHECK(dq_bus_write8(bus, DQ_GAME_RAM_MIRROR_0 + DQ_GAME_RAM_SIZE - 1u,
                        0x7Eu));
    uint8_t byte = 0u;
    CHECK(dq_bus_read8(bus, DQ_GAME_RAM_BASE + DQ_GAME_RAM_SIZE - 1u,
                       &byte));
    CHECK_EQ_INT(byte, 0x7Eu);

    /* The two I/O accesses that precede every other instruction in the crt0. */
    CHECK(dq_bus_write32(bus, DQ_DS_REG_IME, 0x04000000u));
    CHECK_EQ_INT(io->irq.ime, 0u);
    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read16(bus, DQ_DS_REG_VCOUNT, &half));
    CHECK_EQ_INT(half, 0u);

    /* The startup's first two clears now land in real stores, and the +0x400
     * mirror window is the same bytes rather than a second array. */
    CHECK(dq_bus_write32(bus, 0x05000000u, 0x7C1F7C1Fu));
    CHECK(dq_bus_read32(bus, 0x05000000u, &word));
    CHECK_EQ_INT(word, 0x7C1F7C1Fu);
    CHECK(dq_bus_write32(bus, 0x07000000u, 0u));

    /* The DS mirrors the upper kilobyte; that window is not modeled yet, so an
     * access there faults instead of being silently redirected. */
    CHECK(!dq_bus_read32(bus, 0x05000400u, &word));
    CHECK(!dq_bus_read32(bus, 0x070007FCu, &word));

    /* Still unmapped, and recorded as such: I/O the reset path does not use.
     * TIMER0 (0x04000100) and IE/IF (0x04000210/14) are modeled now; the
     * next timer at 0x04000104 is not. */
    const uint32_t faults = bus->fault_count;
    CHECK(!dq_bus_read32(bus, 0x04001008u, &word)); /* BG0CNTSUB */
    CHECK(!dq_bus_read32(bus, 0x04000104u, &word)); /* TIMER1 */
    CHECK(!dq_bus_read32(bus, 0x06000000u, &word)); /* LCDC VRAM banks */
    CHECK(!dq_bus_read8(bus, 0x02800000u, &byte));   /* unmodeled mirror */
    CHECK_EQ_INT(bus->fault_count, faults + 4u);
}

TEST_CASE(test_game_runtime_reset_contract) {
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    CHECK(cpu != NULL);

    /* Dirty the CPU, then require reset to restore the guest reset contract. */
    CHECK(dq_cpu_set_reg(cpu, 0u, 0x12345678u));
    CHECK(dq_cpu_set_reg(cpu, 13u, 0x022FFF00u));
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000800u));
    CHECK(dq_cpu_set_cpsr(cpu, DQ_CPU_MODE_USER));

    /* A guest reset also puts the modeled I/O and VRAM back at reset values. */
    CHECK(dq_bus_write32(dq_game_runtime_bus(), DQ_DS_REG_IME, 1u));
    CHECK(dq_bus_write32(dq_game_runtime_bus(), DQ_DS_PALETTE_BASE, 0xFFFFu));

    CHECK(dq_game_runtime_reset());
    CHECK_EQ_INT(dq_game_runtime_io()->irq.ime, 0u);
    uint32_t cleared = 0xFFFFFFFFu;
    CHECK(dq_bus_read32(dq_game_runtime_bus(), DQ_DS_PALETTE_BASE, &cleared));
    CHECK_EQ_INT(cleared, 0u);
    CHECK_EQ_INT(cpu->cpsr, DQ_CPU_CPSR_RESET);
    CHECK_EQ_INT(cpu->cpsr, 0x000000D3u);
    CHECK_EQ_INT(dq_cpu_get_mode(cpu), DQ_CPU_MODE_SUPERVISOR);
    for (unsigned i = 0; i < DQ_CPU_REGISTER_COUNT; ++i) {
        CHECK_EQ_INT(cpu->r[i], 0u);
    }

    dq_runtime *rt = dq_game_runtime_state();
    CHECK(rt != NULL);
    CHECK_EQ_INT(rt->return_depth, 0u);
    CHECK_EQ_INT(rt->fault, DQ_RUNTIME_FAULT_NONE);
    CHECK(!dq_runtime_stopped(rt));
}

TEST_CASE(test_game_runtime_ram_window) {
    dq_bus *bus = dq_game_runtime_bus();
    CHECK(bus != NULL);

    CHECK(dq_bus_write8(bus, DQ_GAME_RAM_BASE + 0x10u, 0xA5u));
    uint8_t byte = 0u;
    CHECK(dq_bus_read8(bus, DQ_GAME_RAM_BASE + 0x10u, &byte));
    CHECK_EQ_INT(byte, 0xA5u);

    /* Outside every window: faults, no fabricated value, RAM untouched. Note
     * that 0x02400000 is the first main-RAM mirror and that the byte just
     * below main RAM (0x01FFFFFF) is the ITCM's last byte, not a hole. */
    const uint32_t faults = bus->fault_count;
    uint8_t before = byte;
    CHECK(!dq_bus_read8(bus, DQ_GAME_ITCM_BASE - 1u, &byte));
    CHECK(!dq_bus_read8(bus, DQ_GAME_RAM_MIRROR_0 + DQ_GAME_RAM_SIZE, &byte));
    CHECK_EQ_INT(byte, before);
    CHECK(bus->fault_count >= faults + 2u);
    CHECK(dq_bus_read8(bus, DQ_GAME_RAM_MIRROR_0 + DQ_GAME_RAM_SIZE - 1u, &byte));

    /* The ITCM is a separate 32 KiB array: its last byte is RAM, a store there
     * is not a main-RAM store, and main RAM still reads its own byte. */
    CHECK(dq_bus_read8(bus, DQ_GAME_RAM_BASE - 1u, &byte));
    CHECK(dq_bus_write8(bus, DQ_GAME_ITCM_BASE + 0x10u, 0x5Au));
    CHECK(dq_bus_read8(bus, DQ_GAME_ITCM_BASE + 0x10u, &byte));
    CHECK_EQ_INT(byte, 0x5Au);
    CHECK(dq_bus_read8(bus, DQ_GAME_RAM_BASE + 0x10u, &byte));
    CHECK_EQ_INT(byte, 0xA5u);
}

TEST_CASE(test_game_runtime_image_load) {
    dq_bus *bus = dq_game_runtime_bus();
    const uint8_t image[4] = {0x11u, 0x22u, 0x33u, 0x44u};

    CHECK(!dq_game_runtime_load_image(NULL, 4u));
    CHECK(!dq_game_runtime_load_image(image, 0u));
    CHECK(!dq_game_runtime_load_image(image, DQ_GAME_RAM_SIZE + 1u));

    CHECK(dq_game_runtime_load_image(image, sizeof image));
    uint32_t word = 0u;
    CHECK(dq_bus_read32(bus, DQ_GAME_RAM_BASE, &word));
    CHECK_EQ_INT(word, 0x44332211u);

    /* Bytes past the image stay defined (init zero-filled them; load writes
     * only `size`). */
    uint8_t after = 0xFFu;
    CHECK(dq_bus_read8(bus, DQ_GAME_RAM_BASE + sizeof image, &after));
    CHECK_EQ_INT(after, 0u);
}

TEST_CASE(test_game_runtime_bank_and_entry) {
    dq_runtime *rt = dq_game_runtime_state();
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    CHECK(rt != NULL);
    CHECK(cpu != NULL);

    /* No bank yet: entry refuses rather than inventing a target. */
    CHECK(!dq_game_runtime_enter(0x02000100u));

    CHECK(!dq_game_runtime_register_bank(NULL));
    CHECK(dq_game_runtime_register_bank(&g_fake_bank));
    CHECK(!dq_game_runtime_register_bank(&g_fake_bank)); /* one bank only */

    g_calls = 0;
    CHECK(dq_game_runtime_reset());
    CHECK(dq_game_runtime_enter(0x02000100u));
    CHECK_EQ_INT(g_calls, 1u);
    CHECK_EQ_INT(cpu->r[15], 0x02000100u);
    CHECK_EQ_INT(rt->dispatches, 1u);
    CHECK_EQ_INT(rt->exchanges, 1u);
    CHECK(dq_runtime_active() == rt); /* the owned runtime drives the helpers */

    /* A miss is visible and stops the slice; no silent return. */
    g_calls = 0;
    CHECK(!dq_game_runtime_enter(0x02000200u));
    CHECK_EQ_INT(g_calls, 0u);
    CHECK_EQ_INT(rt->fault, DQ_RUNTIME_FAULT_DISPATCH);
    CHECK_EQ_INT(rt->fault_pc, 0x02000200u);
    CHECK(dq_runtime_stopped(rt));

    /* Reset clears the fault, hands the active slot back and keeps the bank. */
    CHECK(dq_game_runtime_reset());
    CHECK_EQ_INT(rt->fault, DQ_RUNTIME_FAULT_NONE);
    CHECK(rt->bank == &g_fake_bank);
    CHECK(dq_runtime_active() != rt);
}

/* M2-114: the reset entry runs through the owned interpreter instead of
 * ending in a dispatch fault. The fixture words are ARM encodings, not game
 * bytes; the real image is read only when DQIX_ARM9_BIN names it. */
TEST_CASE(test_game_runtime_executes_reset_entry) {
    dq_runtime *rt = dq_game_runtime_state();
    CHECK(rt != NULL);
    /* Bound lazily: the generated path never initializes it. */
    CHECK(dq_game_runtime_interp() == NULL);

    static uint32_t image[520]; /* 0x820 bytes: the entry lives at 0x800 */
    memset(image, 0, sizeof image);
    image[512] = 0xE3A0C301u; /* mov ip,#0x04000000 */
    image[513] = 0xE58CC208u; /* str ip,[ip,#0x208] (IME) */
    image[514] = 0xE1DC00B6u; /* ldrh r0,[ip,#6] (VCOUNT) */
    image[515] = 0xE3500000u; /* cmp r0,#0 */
    image[516] = 0x1AFFFFFCu; /* bne -4 (back to the poll; VCOUNT reads 0) */
    image[517] = 0xEB000000u; /* bl +0 -> 0x0200081C */
    image[519] = 0xEE110F10u; /* mrc p15 (coprocessor) */

    CHECK(dq_game_runtime_reset());
    CHECK(dq_game_runtime_load_image(image, sizeof image));
    CHECK(!dq_game_runtime_enter_interpreted(0x02000800u, 64u));
    dq_interp *it = dq_game_runtime_interp();
    CHECK(it != NULL);
    /* The runtime now installs the guest ARM946E-S CP15 model, so the MRC at
     * 0x0200081C is no longer an unlowered op: the guest executes it and the
     * run ends on the instruction budget instead. The CP15 refusal contract is
     * covered by tests/test_cp15_guest.c. */
    CHECK_EQ_INT(rt->fault, DQ_RUNTIME_FAULT_STOP);
    CHECK_EQ_STR(rt->fault_detail, "budget");
    CHECK_EQ_INT(it->executed, 64u);
    CHECK_EQ_INT(dq_game_runtime_io()->irq.ime, 0u);

    /* The owner's image, when named: the same path on the real crt0. A
     * missing variable is a visible skip; a named image that cannot be
     * opened or run is a failure, never a silent skip. */
    const char *path = getenv("DQIX_ARM9_BIN");
    if (path == NULL) {
        fprintf(stderr, "real-image skipped (DQIX_ARM9_BIN unset)\n");
    } else {
        FILE *file = fopen(path, "rb");
        if (file == NULL) {
            fprintf(stderr, "real-image FAILED (cannot open %s)\n", path);
            CHECK(file != NULL);
        }
        if (file != NULL) {
            fprintf(stderr, "real-image ran (%s)\n", path);
            CHECK_EQ_INT(fseek(file, 0, SEEK_END), 0);
            const long size = ftell(file);
            CHECK(size > 0 && (unsigned long)size <= DQ_GAME_RAM_SIZE);
            rewind(file);
            if (size > 0 && (unsigned long)size <= DQ_GAME_RAM_SIZE) {
                uint8_t *bytes = (uint8_t *)malloc((size_t)size);
                CHECK(bytes != NULL);
                if (bytes != NULL) {
                    CHECK_EQ_INT(fread(bytes, 1, (size_t)size, file),
                                 (size_t)size);
                    CHECK(dq_game_runtime_reset());
                    CHECK(dq_game_runtime_load_image(bytes, (size_t)size));
                    CHECK(!dq_game_runtime_enter_interpreted(0x02000800u,
                                                             1000u));
                    const dq_interp *real = dq_game_runtime_interp();
                    CHECK(real != NULL);
                    CHECK_EQ_INT(rt->fault, DQ_RUNTIME_FAULT_STOP);
                    /* Measured on the owner's image (2026-12-08): with the
                     * guest CP15 model installed, the entry passes the VCOUNT
                     * poll and the CP15 setup at 0x02000AB0, sets the three
                     * mode stacks, and is cut off by the 1000-instruction
                     * budget inside the first 16 KiB word-fill loop at
                     * 0x02000958. It is a truncation, not a fault. The
                     * console's own report for build 2397cce carries the same
                     * four values, so this is the runtime's behaviour and not
                     * a host-only path. */
                    CHECK_EQ_INT(rt->fault_pc, 0x02000958u);
                    CHECK_EQ_STR(rt->fault_detail, "budget");
                    CHECK_EQ_INT(real->executed, 1000u);
                    free(bytes);
                }
            }
            fclose(file);
        }
    }
}

/* G1: the fixed step and the IRQ exception entry. A timer overflow with IME
 * and IE set and CPSR.I clear must enter the handler the guest installed at
 * DTCM+0x3FFC exactly once and leave the state a handler prologue expects; the
 * same request masked must do nothing (CTR-254: the entry is
 * `dq_guest_irq_enter`, shared with the host harness, not a jump to 0x18). */
static const uint32_t kTestIrqHandler = 0x02000300u;

/* Install what the guest's own crt0 installs before the first interrupt: the
 * handler word at DTCM+0x3FFC and the DTCM base the IRQ stack is derived from.
 * A reset does not clear guest RAM, so one install per case is enough; until
 * both exist the entry refuses with `no-handler` / `no-irq-stack` rather than
 * fabricating a frame (CTR-254). */
static void install_irq_fixture(uint32_t handler) {
    dq_bus *bus = dq_game_runtime_bus();
    CHECK(bus != NULL);
    CHECK(dq_bus_write32(bus, DQ_GUEST_IRQ_HANDLER_PTR, handler));
    CHECK(dq_bus_write32(bus, DQ_GUEST_IRQ_STACK_CONST_PTR, DQ_GAME_DTCM_BASE));
}

TEST_CASE(test_game_runtime_irq_entry) {
    dq_ds_io *io = dq_game_runtime_io();
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    dq_bus *bus = dq_game_runtime_bus();
    CHECK(io != NULL);
    CHECK(cpu != NULL);
    CHECK(bus != NULL);
    install_irq_fixture(kTestIrqHandler);

    /* Reload 0xFFFF so a single guest cycle wraps timer 0. */
    /* Phase A: CPSR.I masks a request that is otherwise pending. */
    CHECK(dq_game_runtime_reset());
    dq_guest_timer_set_reload(&io->irq, 0u, 0xFFFFu);
    dq_guest_timer_set_control(&io->irq, 0u, DQ_TIMER_START | DQ_TIMER_IRQ);
    dq_guest_irq_write_ie(&io->irq, DQ_GUEST_IF_TIMER0);
    dq_guest_irq_write_ime(&io->irq, 1u);
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000400u));

    dq_game_runtime_step_info info = {0};
    CHECK(dq_game_runtime_step(1u, &info));
    CHECK(!info.delivered);
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_TIMER0, DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(dq_game_runtime_irq_entries(), 0u);

    /* Phase B: clearing I lets the same pending request through, once. */
    CHECK(dq_cpu_set_cpsr(cpu, cpu->cpsr & ~DQ_CPSR_I_BIT));
    CHECK(dq_game_runtime_step(0u, &info));
    CHECK(info.delivered);
    CHECK_EQ_INT(info.source, DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(info.vector, kTestIrqHandler);
    CHECK_EQ_INT(dq_game_runtime_irq_entries(), 1u);
    CHECK_EQ_INT(cpu->r[15], kTestIrqHandler);
    CHECK_EQ_INT(cpu->r[14], 0x02000404u);
    CHECK_EQ_INT((int)dq_cpu_get_mode(cpu), (int)DQ_CPU_MODE_IRQ);
    CHECK((cpu->cpsr & DQ_CPSR_I_BIT) != 0u);
    uint32_t spsr = 0u;
    CHECK(dq_cpu_get_spsr(cpu, DQ_CPU_MODE_IRQ, &spsr));
    CHECK_EQ_INT(spsr & DQ_CPSR_MODE_MASK, DQ_CPU_MODE_SUPERVISOR);
    CHECK_EQ_INT(spsr & DQ_CPSR_I_BIT, 0u);

    /* The entry does not acknowledge: hardware clears IF in the handler. */
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_TIMER0, DQ_GUEST_IF_TIMER0);

    /* Handler-style acknowledge plus a simulated return, then a quiet step. */
    dq_guest_timer_set_control(&io->irq, 0u, 0u);
    CHECK(dq_game_runtime_irq_acknowledge(DQ_GUEST_IF_TIMER0));
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_TIMER0, 0u);
    CHECK(dq_cpu_set_cpsr(cpu, (cpu->cpsr & ~DQ_CPSR_MODE_MASK) |
                                  DQ_CPU_MODE_SUPERVISOR));
    dq_game_runtime_step_info quiet = {0};
    CHECK(dq_game_runtime_step(16u, &quiet));
    CHECK(!quiet.delivered);

    /* No installed handler is a named refusal, never a fabricated frame. */
    CHECK(dq_cpu_set_cpsr(cpu, (cpu->cpsr & ~DQ_CPSR_I_BIT)));
    CHECK(dq_bus_write32(bus, DQ_GUEST_IRQ_HANDLER_PTR, 0u));
    io->irq.iflags |= DQ_GUEST_IF_TIMER0;
    CHECK(dq_game_runtime_step(0u, &quiet));
    CHECK(!quiet.delivered);
    CHECK_EQ_INT(dq_game_runtime_irq_entries(), 1u);
    CHECK_EQ_STR(dq_game_runtime_irq_refusal_reason(), "no-handler");
    CHECK_EQ_INT((int)dq_cpu_get_mode(cpu), (int)DQ_CPU_MODE_SUPERVISOR);
    /* Put the installed handler back for the phases below. */
    install_irq_fixture(kTestIrqHandler);

    /* Phase C: IME clear gates the source out even with CPSR.I clear. */
    CHECK(dq_game_runtime_reset());
    dq_guest_timer_set_reload(&io->irq, 0u, 0xFFFFu);
    dq_guest_timer_set_control(&io->irq, 0u, DQ_TIMER_START | DQ_TIMER_IRQ);
    dq_guest_irq_write_ie(&io->irq, DQ_GUEST_IF_TIMER0);
    dq_guest_irq_write_ime(&io->irq, 0u);
    CHECK(dq_cpu_set_cpsr(cpu, cpu->cpsr & ~DQ_CPSR_I_BIT));
    CHECK(dq_game_runtime_step(1u, &info));
    CHECK(!info.delivered);
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_TIMER0, DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(dq_game_runtime_irq_entries(), 0u);

    /* Phase D: an interruption in Thumb state returns +2, not +4. */
    CHECK(dq_game_runtime_reset());
    dq_guest_timer_set_reload(&io->irq, 0u, 0xFFFFu);
    dq_guest_timer_set_control(&io->irq, 0u, DQ_TIMER_START | DQ_TIMER_IRQ);
    dq_guest_irq_write_ie(&io->irq, DQ_GUEST_IF_TIMER0);
    dq_guest_irq_write_ime(&io->irq, 1u);
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000400u));
    CHECK(dq_cpu_set_cpsr(cpu, (cpu->cpsr & ~DQ_CPSR_I_BIT) | DQ_CPSR_T_BIT));
    CHECK(dq_game_runtime_step(1u, &info));
    CHECK(info.delivered);
    CHECK_EQ_INT(cpu->r[14], 0x02000402u);
    CHECK((cpu->cpsr & DQ_CPSR_T_BIT) == 0u);
}

/* The CTR frame loop advances the frame clock, then calls
 * dq_game_runtime_step once per step it produced, and reports the outcome.
 * This locks that contract: N clock steps are N runtime advances; a delivery
 * happens only for a pending, unmasked, I-clear source; and the entry's own
 * I-set state prevents a second delivery until a handler returns. */
TEST_CASE(test_game_runtime_step_loop_contract) {
    dq_ds_io *io = dq_game_runtime_io();
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    CHECK(io != NULL);
    CHECK(cpu != NULL);
    CHECK(dq_game_runtime_reset());
    install_irq_fixture(kTestIrqHandler);

    /* The loop's step count comes from the frame clock, so the two must agree
     * on what one step is before the runtime is driven. */
    dq_frame_clock clock;
    CHECK(dq_frame_clock_init(&clock, 1000000u, 60u, 4u));
    uint32_t alpha = 0u;
    const uint32_t steps =
        dq_frame_clock_advance(&clock, clock.step_ticks * 3u, &alpha);
    CHECK_EQ_INT(steps, 3u);

    dq_guest_timer_set_reload(&io->irq, 0u, 0xFFFFu);
    dq_guest_timer_set_control(&io->irq, 0u, DQ_TIMER_START | DQ_TIMER_IRQ);
    dq_guest_irq_write_ie(&io->irq, DQ_GUEST_IF_TIMER0);
    dq_guest_irq_write_ime(&io->irq, 1u);
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000800u));
    CHECK(dq_cpu_set_cpsr(cpu, cpu->cpsr & ~DQ_CPSR_I_BIT));

    uint32_t advanced = 0u;
    uint32_t delivered = 0u;
    for (uint32_t i = 0; i < steps; ++i) {
        dq_game_runtime_step_info info = {0};
        if (dq_game_runtime_step(1u, &info)) {
            advanced++;
            if (info.delivered) {
                delivered++;
            }
        }
    }
    CHECK_EQ_INT(advanced, steps);
    CHECK_EQ_INT(delivered, 1u);
    CHECK_EQ_INT(dq_game_runtime_irq_entries(), 1u);

    /* IME clear: requests accumulate in IF but no step delivers. */
    CHECK(dq_game_runtime_reset());
    dq_guest_timer_set_reload(&io->irq, 0u, 0xFFFFu);
    dq_guest_timer_set_control(&io->irq, 0u, DQ_TIMER_START | DQ_TIMER_IRQ);
    dq_guest_irq_write_ie(&io->irq, DQ_GUEST_IF_TIMER0);
    dq_guest_irq_write_ime(&io->irq, 0u);
    CHECK(dq_cpu_set_cpsr(cpu, cpu->cpsr & ~DQ_CPSR_I_BIT));
    delivered = 0u;
    for (uint32_t i = 0; i < 4u; ++i) {
        dq_game_runtime_step_info info = {0};
        CHECK(dq_game_runtime_step(1u, &info));
        if (info.delivered) {
            delivered++;
        }
    }
    CHECK_EQ_INT(delivered, 0u);
    CHECK_EQ_INT(dq_game_runtime_irq_entries(), 0u);
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_TIMER0, DQ_GUEST_IF_TIMER0);
}

/* M2-199: a step retires generated instructions and advances guest time by what
 * the bank ticked, not only by the requested cycles. The synthetic body retires
 * instructions until the runtime's yield check stops it and ticks two cycles
 * per instruction, so the accounting is observable. */
static void step_body(void) {
    while (!runtime_should_yield_slow()) {
        runtime_insn_slow();
        runtime_tick_slow(2u);
    }
}

static bool step_lookup(void *context, uint32_t addr, unsigned thumb,
                        void (**out_fn)(void)) {
    (void)context;
    if (addr == 0x02000010u && thumb == 0u) {
        *out_fn = step_body;
        return true;
    }
    return false;
}

static const dq_generated_bank g_step_bank = {
    "step-synthetic", step_lookup, NULL, 1u,
};

TEST_CASE(test_game_runtime_step_executes) {
    dq_ds_io *io = dq_game_runtime_io();
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    CHECK(io != NULL);
    CHECK(cpu != NULL);
    CHECK(dq_game_runtime_reset());
    CHECK(dq_game_runtime_register_bank(&g_step_bank));

    /* The step retires exactly the requested allowance and reports the cycles
     * the bank itself ticked. */
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000010u));
    dq_game_runtime_step_info info = {0};
    CHECK(dq_game_runtime_step(10u, &info));
    CHECK(info.executed);
    CHECK_EQ_INT(info.insns, 10u);
    CHECK_EQ_INT(info.cycles, 20u);
    CHECK(!info.delivered);
    CHECK_EQ_INT(cpu->r[15], 0x02000010u);

    /* The timer model sees the bank's cycles, not the requested ones. */
    CHECK(dq_game_runtime_reset());
    dq_guest_timer_set_reload(&io->irq, 0u, 0xFFFFu);
    dq_guest_timer_set_control(&io->irq, 0u, DQ_TIMER_START | DQ_TIMER_IRQ);
    dq_guest_irq_write_ie(&io->irq, DQ_GUEST_IF_TIMER0);
    dq_guest_irq_write_ime(&io->irq, 1u);
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000010u));
    CHECK(dq_cpu_set_cpsr(cpu, cpu->cpsr & ~DQ_CPSR_I_BIT));
    CHECK(dq_game_runtime_step(2u, &info));
    CHECK_EQ_INT(info.insns, 2u);
    CHECK_EQ_INT(info.cycles, 4u);
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_TIMER0, DQ_GUEST_IF_TIMER0);

    /* A PC the bank does not own runs nothing, records no fault, and still
     * advances the requested cycles. */
    CHECK(dq_game_runtime_reset());
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000020u));
    CHECK(dq_game_runtime_step(5u, &info));
    CHECK(!info.executed);
    CHECK_EQ_INT(info.insns, 0u);
    CHECK_EQ_INT(info.cycles, 5u);
    CHECK_EQ_INT(dq_game_runtime_state()->fault, DQ_RUNTIME_FAULT_NONE);

    CHECK(dq_game_runtime_unregister_bank());
}

/* M2-200: the IRQ vector is executable and the exception return is the guest's
 * own instruction, not the runtime's. The handler below acks the way a real one
 * would and returns with `SUBS PC, LR, #4` — `runtime_exception_return(lr - 4)`
 * — because that is how the emitted bank lowers the exception-return form. The
 * entry wrote LR = interrupted + 4, so the subtraction resumes at the
 * interrupted instruction and SPSR_irq restores the pre-entry CPSR exactly. */
static unsigned g_irq_handler_runs;

static void irq_handler_body(void) {
    g_irq_handler_runs++;
    dq_game_runtime_irq_acknowledge(DQ_GUEST_IF_TIMER0);
    runtime_insn_slow();
    runtime_exception_return(dq_game_runtime_cpu()->r[14] - 4u);
}

/* The interrupted body: one retired instruction and two ticked cycles, so the
 * timer wraps inside the slice. */
static void irq_main_body(void) {
    runtime_insn_slow();
    runtime_tick_slow(2u);
}

static bool irq_lookup(void *context, uint32_t addr, unsigned thumb,
                       void (**out_fn)(void)) {
    (void)context;
    if (thumb != 0u) {
        return false;
    }
    if (addr == kTestIrqHandler) {
        *out_fn = irq_handler_body;
        return true;
    }
    if (addr == 0x02000200u) {
        *out_fn = irq_main_body;
        return true;
    }
    return false;
}

static const dq_generated_bank g_irq_bank = {
    "irq-synthetic", irq_lookup, NULL, 1u,
};

TEST_CASE(test_game_runtime_irq_vector_and_return) {
    dq_ds_io *io = dq_game_runtime_io();
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    CHECK(io != NULL);
    CHECK(cpu != NULL);
    /* The runtime is process-wide and earlier cases leave their synthetic bank
     * registered; start from no bank so the vector-coverage case below tests
     * this bank alone. */
    for (unsigned i = 0; i < 8u && dq_game_runtime_state()->bank_count != 0u;
         ++i) {
        CHECK(dq_game_runtime_unregister_bank());
    }
    CHECK(dq_game_runtime_reset());
    install_irq_fixture(kTestIrqHandler);
    CHECK(dq_game_runtime_register_bank(&g_irq_bank));

    /* Supervisor body at 0x02000200, unmasked timer that wraps in its slice. */
    dq_guest_timer_set_reload(&io->irq, 0u, 0xFFFFu);
    dq_guest_timer_set_control(&io->irq, 0u, DQ_TIMER_START | DQ_TIMER_IRQ);
    dq_guest_irq_write_ie(&io->irq, DQ_GUEST_IF_TIMER0);
    dq_guest_irq_write_ime(&io->irq, 1u);
    CHECK(dq_cpu_set_reg(cpu, 13u, 0x023E4000u)); /* Supervisor SP */
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000200u));
    CHECK(dq_cpu_set_cpsr(cpu, cpu->cpsr & ~DQ_CPSR_I_BIT));
    const uint32_t supervisor_cpsr = cpu->cpsr;

    g_irq_handler_runs = 0u;
    dq_game_runtime_step_info info = {0};
    CHECK(dq_game_runtime_step(2u, &info));
    CHECK(info.executed);
    CHECK(info.delivered);
    CHECK(!info.vector_unbanked);
    CHECK_EQ_INT(cpu->r[15], kTestIrqHandler);
    CHECK_EQ_INT(cpu->r[14], 0x02000204u);
    CHECK_EQ_INT((int)dq_cpu_get_mode(cpu), (int)DQ_CPU_MODE_IRQ);

    /* Stop the timer first: a still-running 0xFFFF reload would wrap again
     * during the handler step's cycle advance and re-deliver before the return
     * could be observed. */
    dq_guest_timer_set_control(&io->irq, 0u, 0u);

    /* The vector step runs the handler, which acknowledges and returns. */
    CHECK(dq_game_runtime_step(4u, &info));
    CHECK(info.executed);
    CHECK(!info.vector_unbanked);
    CHECK_EQ_INT(g_irq_handler_runs, 1u);
    CHECK_EQ_INT((int)dq_cpu_get_mode(cpu), (int)DQ_CPU_MODE_SUPERVISOR);
    CHECK_EQ_INT(cpu->cpsr, supervisor_cpsr); /* SPSR_irq restored exactly */
    CHECK_EQ_INT(cpu->cpsr & DQ_CPSR_I_BIT, 0u);
    CHECK_EQ_INT(cpu->r[15], 0x02000200u); /* interrupted instruction */
    CHECK_EQ_INT(cpu->r[13], 0x023E4000u); /* Supervisor bank swapped back */
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_TIMER0, 0u);

    /* Because I really was restored, a fresh request is delivered again. */
    io->irq.iflags |= DQ_GUEST_IF_TIMER0;
    CHECK(dq_game_runtime_step(0u, &info));
    CHECK(info.delivered);
    CHECK_EQ_INT(dq_game_runtime_irq_entries(), 2u);
    CHECK_EQ_INT(cpu->r[15], kTestIrqHandler);

    /* An unbanked vector is a named state, not a silent no-op: this bank owns
     * the interrupted body but not the vector. */
    CHECK(dq_game_runtime_unregister_bank());
    CHECK(dq_game_runtime_register_bank(&g_step_bank));
    CHECK_EQ_INT(cpu->r[15], kTestIrqHandler);
    CHECK(dq_game_runtime_step(2u, &info));
    CHECK(!info.executed);
    CHECK(info.vector_unbanked);
    CHECK_EQ_INT(cpu->r[15], kTestIrqHandler);

    /* A normal-mode stop where no bank owns the PC is named as well (CTR-271).
     * Before this the run could stop here and still report `fault: none` with
     * no reason, which read like an idle loop. */
    dq_guest_irq_write_ime(&io->irq, 0u); /* keep IRQ delivery out of it */
    /* The previous block left the CPU in IRQ mode on purpose; the flag under
     * test is the normal-mode one, so restore the interrupted CPSR. */
    CHECK(dq_cpu_set_cpsr(cpu, supervisor_cpsr));
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x020FF000u));
    dq_game_runtime_step_info blind = {0};
    CHECK(dq_game_runtime_step(16u, &blind));
    CHECK(!blind.executed);
    CHECK(blind.uncovered);
    CHECK(!blind.vector_unbanked);
    CHECK_EQ_INT(blind.insns, 0u);

    /* A covered step clears it: the flag says "nothing ran because of
     * coverage", not "nothing ran". */
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000200u));
    CHECK(dq_game_runtime_step(0u, &blind));
    CHECK(!blind.uncovered);

    CHECK(dq_game_runtime_unregister_bank());
}

/* CTR-276: VBlank is the second IRQ source. A tick with DISPSTAT's enable set
 * latches IF bit 0; IME 0 holds it as a request with no delivery. Once IME, IE
 * and CPSR.I all allow, the handler is entered once (LR_irq = interrupted + 4),
 * the acknowledge clears the bit, and the next step returns to the interrupted
 * PC the entry saved. */
TEST_CASE(test_game_runtime_vblank_irq) {
    static const uint32_t kInterrupted = 0x02000400u;
    dq_ds_io *io = dq_game_runtime_io();
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    dq_bus *bus = dq_game_runtime_bus();
    CHECK(io != NULL);
    CHECK(cpu != NULL);
    CHECK(bus != NULL);
    install_irq_fixture(kTestIrqHandler);
    CHECK(dq_game_runtime_reset());

    CHECK(dq_bus_write16(bus, DQ_DS_REG_DISPSTAT,
                         (uint16_t)DQ_DS_DISPSTAT_VBLANK_IRQ));
    dq_guest_irq_write_ie(&io->irq, DQ_GUEST_IF_VBLANK);
    dq_guest_irq_write_ime(&io->irq, 0u);
    CHECK(dq_cpu_set_reg(cpu, 15u, kInterrupted));
    CHECK(dq_cpu_set_cpsr(cpu, cpu->cpsr & ~DQ_CPSR_I_BIT));

    /* The tick latches the request; IME 0 blocks delivery. */
    dq_game_runtime_vblank();
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_VBLANK, DQ_GUEST_IF_VBLANK);
    dq_game_runtime_step_info info = {0};
    CHECK(dq_game_runtime_step(0u, &info));
    CHECK(!info.delivered);
    CHECK_EQ_INT(dq_game_runtime_irq_entries(), 0u);

    /* IME on: the same request is entered exactly once. */
    dq_guest_irq_write_ime(&io->irq, 1u);
    CHECK(dq_game_runtime_step(0u, &info));
    CHECK(info.delivered);
    CHECK_EQ_INT(info.source, DQ_GUEST_IF_VBLANK);
    CHECK_EQ_INT(info.vector, kTestIrqHandler);
    CHECK_EQ_INT(cpu->r[14], kInterrupted + 4u);
    CHECK_EQ_INT(dq_game_runtime_irq_entries(), 1u);

    /* The handler's acknowledge clears IF. Reaching LR_irq (the return address
     * entry wrote) then restores the interrupted mode; PC lands on LR_irq, which
     * the guest's own trampoline turns into interrupted = LR_irq - 4. */
    CHECK(dq_game_runtime_irq_acknowledge(DQ_GUEST_IF_VBLANK));
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_VBLANK, 0u);
    CHECK(dq_cpu_set_reg(cpu, 15u, kInterrupted + 4u));
    CHECK(dq_game_runtime_step(0u, &info));
    CHECK(!info.delivered);
    CHECK_EQ_INT(cpu->r[15], kInterrupted + 4u);
    CHECK_EQ_INT((int)dq_cpu_get_mode(cpu), (int)DQ_CPU_MODE_SUPERVISOR);
    uint32_t spsr = 0u;
    CHECK(dq_cpu_get_spsr(cpu, DQ_CPU_MODE_IRQ, &spsr));
    CHECK_EQ_INT(spsr & DQ_CPSR_MODE_MASK, DQ_CPU_MODE_SUPERVISOR);
}

/* CTR-277: IntrWait is a halt. The guest retires nothing while it waits, the
 * BIOS's IME=0 rule holds, and a matching VBlank ends it: the bit is cleared
 * when discard was asked, IME is restored and the PC resumes after the SWI. */
TEST_CASE(test_game_runtime_intrwait_halts_until_vblank) {
    dq_ds_io *io = dq_game_runtime_io();
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    dq_bus *bus = dq_game_runtime_bus();
    dq_runtime *rt = dq_game_runtime_state();
    CHECK(io != NULL);
    CHECK(cpu != NULL);
    CHECK(bus != NULL);
    CHECK(rt != NULL);
    CHECK(dq_game_runtime_reset());
    install_irq_fixture(kTestIrqHandler);
    CHECK(dq_bus_write16(bus, DQ_DS_REG_DISPSTAT,
                         (uint16_t)DQ_DS_DISPSTAT_VBLANK_IRQ));
    dq_guest_irq_write_ie(&io->irq, DQ_GUEST_IF_VBLANK);
    dq_guest_irq_write_ime(&io->irq, 1u);
    CHECK(dq_cpu_set_cpsr(cpu, cpu->cpsr & ~DQ_CPSR_I_BIT));
    CHECK(dq_cpu_set_reg(cpu, 15u, 0x02000414u));

    dq_runtime_begin_wait(rt, DQ_GUEST_IF_VBLANK, 1u, 0x02000414u);
    CHECK(dq_runtime_waiting(rt));
    dq_game_runtime_step_info info = {0};
    CHECK(dq_game_runtime_step(16u, &info));
    CHECK(info.executed);
    CHECK(!info.delivered);
    CHECK_EQ_INT(io->irq.ime, 0u);
    CHECK(dq_runtime_waiting(rt));

    /* The VBlank ends the wait: bit cleared (discard), IME back, PC resumed. */
    dq_game_runtime_vblank();
    CHECK(dq_game_runtime_step(16u, &info));
    CHECK(!dq_runtime_waiting(rt));
    CHECK_EQ_INT(cpu->r[15], 0x02000414u);
    CHECK_EQ_INT(io->irq.iflags & DQ_GUEST_IF_VBLANK, 0u);
    CHECK_EQ_INT(io->irq.ime, 1u);
}

void test_game_runtime_all(void);
void test_game_runtime_all(void) {
    test_game_runtime_rejects_before_init();
    test_game_runtime_owns_one_cpu_object();
    test_game_runtime_card_window();
    test_game_runtime_ds_bus_map();
    test_game_runtime_reset_contract();
    test_game_runtime_ram_window();
    test_game_runtime_image_load();
    test_game_runtime_bank_and_entry();
    test_game_runtime_executes_reset_entry();
    test_game_runtime_irq_entry();
    test_game_runtime_step_executes();
    test_game_runtime_step_loop_contract();
    test_game_runtime_irq_vector_and_return();
    test_game_runtime_vblank_irq();
    test_game_runtime_intrwait_halts_until_vblank();
    test_game_runtime_math_block_is_on_the_bus();
    /* Last: it fills the shared bus's I/O table to prove a refusal is named. */
    test_game_runtime_names_a_refused_window();
}
