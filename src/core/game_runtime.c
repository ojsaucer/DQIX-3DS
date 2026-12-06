#include "dqix3ds/game_runtime.h"

#include <string.h>

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/ds_vram.h"

/* The generated-code ABI object. The symbol name is load-bearing: a generated
 * bank declares `extern ArmCpuState g_cpu;` (C++ linkage for a C symbol of the
 * same name), and this definition must resolve it. `dq_guest_cpu` is
 * byte-for-byte `ArmCpuState`; include/dqix3ds/cpu_abi.h asserts that against
 * the real generated header, and include/dqix3ds/guest_cpu.h asserts the size
 * and offsets here. No other translation unit in the application may define
 * `g_cpu`; see the header's link rule. */
dq_guest_cpu g_cpu;

static uint8_t g_game_ram[DQ_GAME_RAM_SIZE];
static uint8_t g_game_itcm[DQ_GAME_ITCM_SIZE];
static dq_bus g_game_bus;
static dq_ds_io g_game_io;
static dq_ds_vram g_game_vram;
static dq_runtime g_game_runtime;
static bool g_game_ready;

/* One mirror, because it is the one the startup proves: its stacks live there.
 * The other DS mirrors stay unmapped until something needs them. */

bool dq_game_runtime_init(void) {
    if (g_game_ready) {
        return true;
    }

    /* A zeroed guest window is part of the reset contract: unmapped game bytes
     * must read as zero rather than as whatever the host heap held. */
    memset(g_game_ram, 0, sizeof g_game_ram);

    /* The ITCM is a separate array, so it is zeroed on its own rather than
     * inheriting main RAM's bytes. */
    memset(g_game_itcm, 0, sizeof g_game_itcm);

    if (!dq_bus_init(&g_game_bus, g_game_ram, sizeof g_game_ram,
                     DQ_GAME_RAM_BASE)) {
        return false;
    }
    if (!dq_bus_attach_ram_alias(&g_game_bus, DQ_GAME_RAM_MIRROR_0,
                                 (uint32_t)sizeof g_game_ram, 0u)) {
        return false;
    }
    if (!dq_bus_attach_ram_window(&g_game_bus, g_game_itcm,
                                  sizeof g_game_itcm, DQ_GAME_ITCM_BASE)) {
        return false;
    }
    dq_ds_io_init(&g_game_io);
    if (dq_ds_io_attach(&g_game_io, &g_game_bus) != DQ_DS_IO_REGION_COUNT) {
        return false;
    }
    dq_ds_vram_init(&g_game_vram);
    if (dq_ds_vram_attach(&g_game_vram, &g_game_bus) != DQ_DS_VRAM_REGION_COUNT) {
        return false;
    }
    if (!dq_cpu_init(&g_cpu)) {
        return false;
    }

    dq_guest_cpu *cpu = dq_cpu_bind(&g_cpu);
    if (!cpu) {
        return false;
    }
    if (!dq_runtime_init(&g_game_runtime, cpu, &g_game_bus)) {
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
    dq_ds_io_init(&g_game_io);
    dq_ds_vram_init(&g_game_vram);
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

dq_ds_io *dq_game_runtime_io(void) {
    return g_game_ready ? &g_game_io : NULL;
}

dq_ds_vram *dq_game_runtime_vram(void) {
    return g_game_ready ? &g_game_vram : NULL;
}
