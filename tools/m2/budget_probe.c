/* M2 memory workload probe: synthetic, deterministic, host-only.
 *
 * There is no M2 workload yet, so the peak arena/guest/asset/VRAM usage in
 * docs/architecture/MEMORY_BUDGET.md is unknown. This probe drives the *real*
 * runtime (`dq_game_runtime_*`) with a fixed access pattern and reports the
 * bytes it touches, two bounded host allocations that model the M2 arena and
 * asset budgets, and one digest over everything it wrote.
 *
 * Every line states what it is:
 *   - `declared` values are compiled sizes from the headers/structs;
 *   - `phase=guest|mmio|vram|bounds` bytes are counted by the real bus;
 *   - `kind=model` allocations are real host heap on a synthetic workload,
 *     because the M6 cache does not exist yet; they bound a cap, not the
 *     game's usage;
 *   - caps come from the M2 *target* table and are checked, never reported
 *     as measurements;
 *   - nothing here is a hardware measurement, an emulator timing, or a claim
 *     about target execution.
 *
 * Two runs print byte-identical output; scripts/check_m2_budget.sh checks it.
 */
#include "dqix3ds/game_runtime.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/ds_vram.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_cpu.h"

#define GUEST_PAGE 0x1000u

/* M2 targets from docs/architecture/MEMORY_BUDGET.md, not measurements. */
#define ASSET_CAP (24u * 1024u * 1024u)
#define ARENA_CAP (8u * 1024u * 1024u)

#define FNV_OFFSET 2166136261u
#define FNV_PRIME 16777619u

typedef struct counters {
    unsigned reads;
    unsigned writes;
    unsigned faults;
} counters;

typedef struct phases {
    unsigned reads;
    unsigned writes;
    unsigned faults;
    unsigned bytes;
} phases;

static uint32_t fnv_bytes(uint32_t hash, const void *data, size_t size) {
    const uint8_t *bytes = (const uint8_t *)data;
    for (size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= FNV_PRIME;
    }
    return hash;
}

static counters snapshot(const dq_bus *bus) {
    counters now;
    now.reads = bus->read_count;
    now.writes = bus->write_count;
    now.faults = bus->fault_count;
    return now;
}

static void report(const char *phase, counters before, counters after,
                   unsigned bytes, phases *total) {
    const unsigned reads = after.reads - before.reads;
    const unsigned writes = after.writes - before.writes;
    const unsigned faults = after.faults - before.faults;
    total->reads += reads;
    total->writes += writes;
    total->faults += faults;
    total->bytes += bytes;
    printf("phase=%s bytes=%u reads=%u writes=%u faults=%u\n", phase, bytes,
           reads, writes, faults);
}

/* Writes one word at each 4 KiB guest page, reads it back, and proves the
 * 0x02400000 mirror is the same bytes. High-water is the whole declared
 * window, because the last page is touched. */
static bool phase_guest(dq_bus *bus, uint32_t *hash, phases *total) {
    const counters before = snapshot(bus);
    const uint32_t pages = DQ_GAME_RAM_SIZE / GUEST_PAGE;
    for (uint32_t page = 0; page < pages; page++) {
        const uint32_t address = DQ_GAME_RAM_BASE + page * GUEST_PAGE;
        const uint32_t value = 0xA5A50000u ^ (page * FNV_PRIME);
        uint32_t read = 0;
        if (!dq_bus_write32(bus, address, value)) {
            return false;
        }
        if (!dq_bus_read32(bus, address, &read) || read != value) {
            return false;
        }
        *hash = fnv_bytes(*hash, &value, sizeof value);
    }
    uint32_t mirrored = 0;
    uint32_t primary = 0;
    if (!dq_bus_read32(bus, DQ_GAME_RAM_MIRROR_0, &mirrored)) {
        return false;
    }
    if (!dq_bus_read32(bus, DQ_GAME_RAM_BASE, &primary)) {
        return false;
    }
    if (mirrored != primary) {
        return false;
    }
    report("guest", before, snapshot(bus), pages * 4u, total);
    printf("guest high_water=%u mirror_ok=1\n", (unsigned)DQ_GAME_RAM_SIZE);
    return true;
}

/* VCOUNT is a no-op write on hardware; IME must read back. */
static bool phase_mmio(dq_bus *bus, dq_ds_io *io, uint32_t *hash,
                       phases *total) {
    const counters before = snapshot(bus);
    const uint32_t ignored = io->ignored_writes;
    uint16_t vcount = 0;
    uint32_t ime = 0;
    if (!dq_bus_write16(bus, DQ_DS_REG_VCOUNT, 0x1234u)) {
        return false;
    }
    if (!dq_bus_read16(bus, DQ_DS_REG_VCOUNT, &vcount)) {
        return false;
    }
    if (!dq_bus_write32(bus, DQ_DS_REG_IME, 1u)) {
        return false;
    }
    if (!dq_bus_read32(bus, DQ_DS_REG_IME, &ime) || ime != 1u) {
        return false;
    }
    if (io->ignored_writes != ignored + 1u) {
        return false;
    }
    *hash = fnv_bytes(*hash, &vcount, sizeof vcount);
    *hash = fnv_bytes(*hash, &ime, sizeof ime);
    report("mmio", before, snapshot(bus), 6, total);
    printf("mmio vcount_write_ignored=1 ime=%u\n", (unsigned)ime);
    return true;
}

/* Word-fills both 1 KiB stores through the bus and reads palette back. */
static bool phase_vram(dq_bus *bus, dq_ds_vram *vram, uint32_t *hash,
                       phases *total) {
    const counters before = snapshot(bus);
    const uint32_t words = DQ_DS_VRAM_BYTES / 4u;
    for (uint32_t i = 0; i < words; i++) {
        const uint32_t value = 0xC0DE0000u ^ i;
        uint32_t read = 0;
        if (!dq_bus_write32(bus, DQ_DS_PALETTE_BASE + 4u * i, value)) {
            return false;
        }
        if (!dq_bus_write32(bus, DQ_DS_OAM_BASE + 4u * i, ~value)) {
            return false;
        }
        if (!dq_bus_read32(bus, DQ_DS_PALETTE_BASE + 4u * i, &read)) {
            return false;
        }
        if (read != value) {
            return false;
        }
        *hash = fnv_bytes(*hash, &value, sizeof value);
    }
    if (vram->palette_writes != words || vram->oam_writes != words) {
        return false;
    }
    report("vram", before, snapshot(bus), (unsigned)(2u * DQ_DS_VRAM_BYTES),
           total);
    printf("vram palette_bytes=%u oam_bytes=%u words=%u\n",
           (unsigned)DQ_DS_VRAM_BYTES, (unsigned)DQ_DS_VRAM_BYTES,
           (unsigned)words);
    return true;
}

/* One access outside the window must fault and leave the value untouched. */
static bool phase_bounds(dq_bus *bus, uint32_t *hash, phases *total) {
    const counters before = snapshot(bus);
    uint32_t value = 0;
    if (dq_bus_read32(bus, 0x03000000u, &value)) {
        return false;
    }
    if (value != 0) {
        return false;
    }
    *hash = fnv_bytes(*hash, &value, sizeof value);
    report("bounds", before, snapshot(bus), 0, total);
    return true;
}

/* A bounded host allocation that models one M2 cap: real heap, fixed chunks,
 * freed before returning, high-water is the peak live bytes. */
static bool phase_allocation(const char *name, size_t cap,
                             const size_t *chunks, size_t count,
                             uint32_t *hash) {
    unsigned char *blocks[16];
    if (count > sizeof blocks / sizeof blocks[0]) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        blocks[i] = NULL;
    }
    size_t live = 0;
    size_t high_water = 0;
    unsigned allocations = 0;
    bool ok = true;
    for (size_t i = 0; i < count; i++) {
        blocks[i] = malloc(chunks[i]);
        if (!blocks[i]) {
            ok = false;
            break;
        }
        memset(blocks[i], (int)(0x5A + i), chunks[i]);
        live += chunks[i];
        allocations++;
        if (live > high_water) {
            high_water = live;
        }
        if (live > cap) {
            ok = false;
            break;
        }
        *hash = fnv_bytes(*hash, blocks[i], chunks[i] < 64u ? chunks[i] : 64u);
    }
    for (size_t i = 0; i < count; i++) {
        free(blocks[i]);
        blocks[i] = NULL;
    }
    printf("phase=%s kind=model cap=%zu high_water=%zu allocations=%u "
           "ok=%d\n", name, cap, high_water, allocations, ok ? 1 : 0);
    return ok;
}

int main(void) {
    static const size_t asset_chunks[] = {
        5u * 1024u * 1024u, 4u * 1024u * 1024u, 3u * 1024u * 1024u,
        3u * 1024u * 1024u, 2u * 1024u * 1024u, 2u * 1024u * 1024u,
    };
    static const size_t arena_chunks[] = {
        1u * 1024u * 1024u, 2u * 1024u * 1024u,
        1u * 1024u * 1024u, 2u * 1024u * 1024u,
    };

    printf("kind=host-probe workload=synthetic-v1\n");
    printf("declared guest_window=%u cpu=%u palette=%u oam=%u bus=%zu "
           "io=%zu vram=%zu runtime=%zu\n",
           (unsigned)DQ_GAME_RAM_SIZE, (unsigned)DQ_CPU_ABI_BYTES,
           (unsigned)DQ_DS_VRAM_BYTES, (unsigned)DQ_DS_VRAM_BYTES,
           sizeof(dq_bus), sizeof(dq_ds_io), sizeof(dq_ds_vram),
           sizeof(dq_runtime));

    if (!dq_game_runtime_init()) {
        printf("verdict: FAIL init\n");
        return 1;
    }
    dq_bus *bus = dq_game_runtime_bus();
    dq_ds_io *io = dq_game_runtime_io();
    dq_ds_vram *vram = dq_game_runtime_vram();
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    if (!bus || !io || !vram || !cpu) {
        printf("verdict: FAIL storage\n");
        return 1;
    }

    uint32_t hash = FNV_OFFSET;
    phases total = {0, 0, 0, 0};
    bool ok = phase_guest(bus, &hash, &total);
    ok = ok && phase_mmio(bus, io, &hash, &total);
    ok = ok && phase_vram(bus, vram, &hash, &total);
    ok = ok && phase_bounds(bus, &hash, &total);
    ok = ok && phase_allocation("asset", ASSET_CAP, asset_chunks,
                                sizeof asset_chunks / sizeof asset_chunks[0],
                                &hash);
    ok = ok && phase_allocation("arena", ARENA_CAP, arena_chunks,
                                sizeof arena_chunks / sizeof arena_chunks[0],
                                &hash);
    if (!ok) {
        printf("verdict: FAIL phase\n");
        return 1;
    }

    printf("totals bytes=%u reads=%u writes=%u faults=%u digest=0x%08X\n",
           total.bytes, total.reads, total.writes, total.faults,
           (unsigned)hash);
    printf("verdict: PASS\n");
    return 0;
}
