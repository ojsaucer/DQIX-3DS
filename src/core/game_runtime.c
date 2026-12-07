#include "dqix3ds/game_runtime.h"
#include "dqix3ds/cp15_guest.h"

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
static uint32_t g_irq_entries; /* IRQ exceptions entered since init/reset */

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
    /* The guest talks to an ARM946E-S CP15. The model is the guest's register
     * file; it never touches the physical ARM11 configuration. */
    static dq_guest_cp15 s_guest_cp15;
    dq_guest_cp15_init(&s_guest_cp15);
    dq_guest_cp15_install(&s_guest_cp15);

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
    g_irq_entries = 0u;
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

/* G1 exception entry (docs/re/M2_IRQ_AUDIT.md). Saves the interrupted CPSR as
 * SPSR_irq, switches banks so the interrupted SP/LR are preserved, points
 * LR_irq at the instruction after the interrupted one, and loads the ARM9 IRQ
 * vector in IRQ mode with I set. `dq_cpu_set_mode` performs the bank swap, so
 * the Supervisor LR/SP the handler would restore are kept in their bank rather
 * than overwritten.
 *
 * The return half is deliberately absent: `SUBS PC, LR, #4` restores CPSR from
 * SPSR and is executed by the guest handler, which no engine runs yet. Nothing
 * here pretends the handler ran. */
static bool take_irq(void) {
    dq_guest_cpu *cpu = dq_cpu_bind(&g_cpu);
    if (!cpu) {
        return false;
    }
    const uint32_t interrupted_cpsr = cpu->cpsr;
    const uint32_t return_address =
        cpu->r[15] +
        (((interrupted_cpsr & DQ_CPSR_T_BIT) != 0u) ? 2u : 4u);
    if (!dq_cpu_set_spsr(cpu, DQ_CPU_MODE_IRQ, interrupted_cpsr) ||
        !dq_cpu_set_mode(cpu, DQ_CPU_MODE_IRQ) ||
        !dq_cpu_set_reg(cpu, 14u, return_address) ||
        !dq_cpu_set_cpsr(cpu, DQ_GUEST_IRQ_ENTRY_CPSR) ||
        !dq_cpu_set_reg(cpu, 15u, DQ_GUEST_IRQ_VECTOR)) {
        return false;
    }
    g_irq_entries++;
    return true;
}

bool dq_game_runtime_step(uint32_t guest_cycles, dq_game_runtime_step_info *out) {
    if (out) {
        out->delivered = false;
        out->source = 0u;
        out->vector = 0u;
    }
    if (!g_game_ready) {
        return false;
    }
    dq_guest_cpu *cpu = dq_cpu_bind(&g_cpu);
    if (!cpu) {
        return false;
    }
    const bool cpsr_i = (cpu->cpsr & DQ_CPSR_I_BIT) != 0u;
    const dq_guest_irq_step_info info =
        dq_ds_io_step(&g_game_io, guest_cycles, cpsr_i);
    if (!info.deliverable || !take_irq()) {
        return true;
    }
    if (out) {
        out->delivered = true;
        out->source = info.source;
        out->vector = DQ_GUEST_IRQ_VECTOR;
    }
    return true;
}

bool dq_game_runtime_irq_acknowledge(uint32_t mask) {
    if (!g_game_ready) {
        return false;
    }
    dq_guest_irq_acknowledge(&g_game_io.irq, mask);
    return true;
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

dq_ds_io *dq_game_runtime_io(void) {
    return g_game_ready ? &g_game_io : NULL;
}

dq_ds_vram *dq_game_runtime_vram(void) {
    return g_game_ready ? &g_game_vram : NULL;
}
