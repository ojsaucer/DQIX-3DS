/* The differential runner's BIOS boundary (CTR-318, CTR-382).
 *
 * The emitted bank calls `runtime_swi` where the guest raises a SWI. Until
 * CTR-382 this file did nothing and counted the call, so a SWI executed on the
 * bank side as a no-op while the reference followed a BIOS vector into memory it
 * does not have: the two engines compared different machines.
 *
 * Now the bank runs the same service file as the product runtime
 * (`src/core/guest_bios.c`, `dq_bios_swi`), through the runtime's own bus, and
 * the reference engine in `tools/m2/diff.cpp` calls the same function through
 * its bus. An unmodelled number is recorded as an unimplemented boundary at the
 * SWI's own address, so the runner reports a named FAIL instead of a wander.
 */
#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_bios.h"
#include "dqix3ds/guest_irq.h"
#include "dqix3ds/memory.h"

static uint32_t g_swi_calls;
static uint32_t g_swi_last_imm;
static uint32_t g_swi_handled;
static uint32_t g_swi_unmodelled;

static uint32_t stub_read(void *context, uint32_t address, unsigned width) {
    dq_bus *bus = context;
    uint32_t value = 0u;
    bool ok = false;
    if (width == 4u) {
        uint32_t word = 0u;
        ok = dq_bus_read32(bus, address, &word);
        value = word;
    } else if (width == 2u) {
        uint16_t half = 0u;
        ok = dq_bus_read16(bus, address, &half);
        value = half;
    } else {
        uint8_t byte = 0u;
        ok = dq_bus_read8(bus, address, &byte);
        value = byte;
    }
    if (!ok) {
        dq_runtime *r = dq_runtime_active();
        if (r != NULL) {
            dq_runtime_bus_fault(r, address, width, false);
        }
    }
    return value;
}

static void stub_write(void *context, uint32_t address, unsigned width,
                       uint32_t value) {
    dq_bus *bus = context;
    bool ok;
    if (width == 4u) {
        ok = dq_bus_write32(bus, address, value);
    } else if (width == 2u) {
        ok = dq_bus_write16(bus, address, (uint16_t)value);
    } else {
        ok = dq_bus_write8(bus, address, (uint8_t)value);
    }
    if (!ok) {
        dq_runtime *r = dq_runtime_active();
        if (r != NULL) {
            dq_runtime_bus_fault(r, address, width, true);
        }
    }
}

void runtime_swi(uint32_t swi_imm) {
    g_swi_calls++;
    g_swi_last_imm = swi_imm & 0xFFu;
    dq_runtime *r = dq_runtime_active();
    dq_guest_cpu *cpu = dq_runtime_active_cpu();
    if (r == NULL || cpu == NULL || r->bus == NULL) {
        return;
    }
    dq_bios_mem mem;
    mem.context = r->bus;
    mem.read = stub_read;
    mem.write = stub_write;
    if (dq_bios_swi(swi_imm, cpu->r, &mem)) {
        ++g_swi_handled;
        return;
    }
    g_swi_unmodelled = swi_imm & 0xFFu;
    const uint32_t width = (cpu->cpsr & DQ_CPSR_T_BIT) ? 2u : 4u;
    dq_runtime_note_unimplemented(r, (cpu->r[15] & ~1u) - width);
}

uint32_t dq_m2_swi_calls(void) { return g_swi_calls; }
uint32_t dq_m2_swi_last_imm(void) { return g_swi_last_imm; }
uint32_t dq_m2_swi_handled(void) { return g_swi_handled; }
uint32_t dq_m2_swi_unmodelled(void) { return g_swi_unmodelled; }
