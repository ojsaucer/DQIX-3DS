#include "dqix3ds/arm7.h"

#include <string.h>

bool dq_arm7_init(dq_arm7 *a7, const void *bios, uint32_t bios_size,
                  uint32_t entry) {
    if (a7 == NULL) {
        return false;
    }
    memset(a7, 0, sizeof *a7);
    if (bios_size > 0u && bios == NULL) {
        return false;
    }
    if (bios_size > DQ_ARM7_BIOS_BASE + 0x4000u) {
        return false;
    }
    a7->bios = (const uint8_t *)bios;
    a7->bios_size = bios_size;
    a7->entry = entry;
    if (!dq_bus_init(&a7->bus, a7->ram, sizeof a7->ram, DQ_ARM7_RAM_BASE)) {
        return false;
    }
    /* The NDS header names 0x02380000 as the ARM7 entry; the BIOS copies the
     * image there before the ARM7 program runs, so both addresses must be the
     * same 64 KiB. */
    if (!dq_bus_attach_ram_alias(&a7->bus, DQ_ARM7_RAM_ALIAS,
                                 DQ_ARM7_RAM_SIZE, 0u)) {
        return false;
    }
    if (bios_size > 0u) {
        /* A RAM window is the only bus view without a device behind it; the
         * BIOS is treated as read-only by convention (nothing writes here). */
        if (!dq_bus_attach_ram_window(&a7->bus, (void *)(uintptr_t)bios,
                                      bios_size, DQ_ARM7_BIOS_BASE)) {
            return false;
        }
    }
    if (!dq_cpu_init(&a7->cpu)) {
        return false;
    }
    if (!dq_interp_init(&a7->interp, &a7->cpu, &a7->bus)) {
        return false;
    }
    a7->last_result = "ok";
    return dq_arm7_reset(a7);
}

bool dq_arm7_reset(dq_arm7 *a7) {
    if (a7 == NULL) {
        return false;
    }
    if (!dq_cpu_init(&a7->cpu)) {
        return false;
    }
    if (!dq_cpu_set_reg(&a7->cpu, 15u, a7->entry)) {
        return false;
    }
    a7->interp.executed = 0u;
    a7->interp.stop_pc = 0u;
    a7->interp.detail = NULL;
    a7->insns = 0u;
    a7->cycles = 0u;
    a7->last_pc = a7->entry;
    a7->last_result = "ok";
    return true;
}

bool dq_arm7_step(dq_arm7 *a7) {
    if (a7 == NULL) {
        return false;
    }
    (void)dq_cpu_get_reg(&a7->cpu, 15u, &a7->last_pc);
    const dq_interp_result result = dq_interp_step(&a7->interp);
    switch (result) {
        case DQ_INTERP_OK:
            a7->insns++;
            a7->last_result = "ok";
            return true;
        case DQ_INTERP_STOP:
            a7->last_result = "stop";
            return false;
        case DQ_INTERP_BUDGET:
            a7->last_result = "budget";
            return false;
        case DQ_INTERP_FAULT_UNIMPLEMENTED:
            a7->last_pc = a7->interp.fault_pc;
            a7->last_result = a7->interp.detail != NULL ? a7->interp.detail
                                                        : "unimplemented";
            return false;
        case DQ_INTERP_FAULT_BUS:
            a7->last_pc = a7->interp.fault_pc;
            a7->last_result = "bus";
            return false;
    }
    a7->last_result = "unimplemented";
    return false;
}

bool dq_arm7_run(dq_arm7 *a7, uint32_t budget, uint32_t stop_pc) {
    if (a7 == NULL) {
        return false;
    }
    a7->interp.stop_pc = stop_pc;
    for (uint32_t i = 0u; i < budget; ++i) {
        if (!dq_arm7_step(a7)) {
            return false;
        }
    }
    a7->last_result = "budget";
    (void)dq_cpu_get_reg(&a7->cpu, 15u, &a7->last_pc);
    return true;
}

bool dq_arm7_refused(const dq_arm7 *a7) {
    if (a7 == NULL || a7->last_result == NULL) {
        return false;
    }
    return strcmp(a7->last_result, "ok") != 0 &&
           strcmp(a7->last_result, "stop") != 0 &&
           strcmp(a7->last_result, "budget") != 0;
}
