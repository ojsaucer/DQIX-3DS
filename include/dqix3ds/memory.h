/* Bounded guest memory bus.
 *
 * Guest addresses are never aliased to host pointers. Main RAM is one explicit
 * caller-provided byte window; MMIO is a small fixed table of non-overlapping
 * regions with callbacks. The first target is the DS 4 MiB main RAM at
 * 0x02000000, but the base and size are supplied by the caller.
 *
 * The bus is byte-lane little-endian. Unaligned RAM accesses are accepted and
 * composed/decomposed bytewise. MMIO callbacks receive only naturally aligned
 * accesses; an unaligned MMIO access faults rather than exposing a synthetic
 * width/address pair to a device. Guest-core alignment faults and ARM rotated
 * load semantics belong above this layer, not in shared memory storage.
 *
 * RAM aliases map extra guest windows onto the same backing bytes. The DS
 * exposes main RAM four times (0x02000000 and the 0x02400000/0x02800000/
 * 0x02C00000 mirrors), and the startup's stacks live in the uncached mirror, so
 * the alias table is what makes those addresses real rather than a second copy
 * that would immediately diverge. An alias is a window, not a device: accesses
 * are plain RAM reads and writes at `offset + (address - base)`.
 */
#ifndef DQIX3DS_MEMORY_H
#define DQIX3DS_MEMORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Every region the runtime attaches before the guest runs must fit: the DS I/O
 * block (DQ_DS_IO_REGION_COUNT, 13), the card and BIOS9 ROM windows (2) and
 * the two VRAM blocks (2) = 17. The old 16 left palette attached and OAM
 * refused, so `dq_game_runtime_init` failed at its `vram` step on hardware
 * (CTR-247, named by the report's `runtime.init`). Room is kept for the two
 * DS-slot windows that can attach later; a full table still makes an attach
 * fail visibly, never a silent drop. */
#define DQ_BUS_MAX_IO_REGIONS 24
#define DQ_BUS_MAX_RAM_ALIASES 4
#define DQ_BUS_MAX_RAM_WINDOWS 2

typedef uint32_t (*dq_bus_io_read_fn)(void *context, uint32_t address,
                                      unsigned width);
typedef void (*dq_bus_io_write_fn)(void *context, uint32_t address,
                                   uint32_t value, unsigned width);

typedef struct dq_bus_io_region {
    uint32_t base;
    uint32_t size;
    dq_bus_io_read_fn read;
    dq_bus_io_write_fn write;
    void *context;
} dq_bus_io_region;

/* One extra guest window onto the RAM backing store: guest [base, base+size)
 * reads and writes ram[offset, offset+size). `size` may be smaller than the
 * RAM window, but never larger than what remains after `offset`. */
typedef struct dq_bus_ram_alias {
    uint32_t base;
    uint32_t size;
    uint32_t offset;
} dq_bus_ram_alias;

/* A RAM window with its own backing bytes, for memory that is not main RAM.
 * The ARM9 ITCM is a separate 32 KiB array whose decoded bank entry is
 * 0x01FF8000 (docs/architecture/M2_COVERAGE.md): it abuts main RAM but is
 * not a view of it, so an alias would be wrong. Guest [base, base+size) reads
 * and writes ram[0, size), byte-lane little-endian and unaligned included. */
typedef struct dq_bus_ram_window {
    uint8_t *ram;
    uint32_t base;
    uint32_t size;
} dq_bus_ram_window;

typedef struct dq_bus {
    uint8_t *ram;
    uint32_t ram_base;
    uint32_t ram_size;
    dq_bus_io_region io[DQ_BUS_MAX_IO_REGIONS];
    uint32_t io_count;
    dq_bus_ram_alias alias[DQ_BUS_MAX_RAM_ALIASES];
    uint32_t alias_count;
    dq_bus_ram_window window[DQ_BUS_MAX_RAM_WINDOWS];
    uint32_t window_count;

    /* Every access attempt is counted, including failed attempts. */
    uint32_t read_count;
    uint32_t write_count;
    uint32_t fault_count;
} dq_bus;

/* Initializes an empty bus with one bounded RAM window. The caller owns the
 * storage and must keep it alive for the bus lifetime. Rejects NULL/zero RAM,
 * sizes that do not fit a 32-bit guest address space, and base+size overflow. */
bool dq_bus_init(dq_bus *bus, void *ram, size_t ram_size, uint32_t ram_base);

/* Adds an MMIO region. Regions must not overlap RAM, a RAM alias or another IO
 * region, must be non-empty, must fit the 32-bit address space, and must have
 * at least one callback. The table is fixed-size; a full table rejects the new
 * region. */
bool dq_bus_attach_io(dq_bus *bus, const dq_bus_io_region *region);

/* Adds a RAM alias window. Rejects an overlap with RAM, another alias or an IO
 * region, a zero size, a window that runs past the end of the address space,
 * and an offset+size beyond the RAM backing store. Aliases are RAM: unaligned
 * and byte-composed accesses are accepted exactly as on the primary window. */
bool dq_bus_attach_ram_alias(dq_bus *bus, uint32_t base, uint32_t size,
                             uint32_t offset);

/* Adds a RAM window with its own bytes. Rejects a NULL/empty store and one
 * larger than 32 bits, an overlap with RAM, an alias, an IO region or another
 * window, and a window that runs past the end of the address space. Accesses
 * are plain RAM: unaligned and byte-composed exactly as on main RAM. */
bool dq_bus_attach_ram_window(dq_bus *bus, void *ram, size_t size,
                              uint32_t base);

/* Little-endian guest accesses. Each returns false and increments fault_count
 * when the access is unmapped, crosses the end of RAM/IO, or lacks a callback
 * for the requested direction. A failed read leaves *out unchanged. */
bool dq_bus_read8(dq_bus *bus, uint32_t address, uint8_t *out);
bool dq_bus_read16(dq_bus *bus, uint32_t address, uint16_t *out);
bool dq_bus_read32(dq_bus *bus, uint32_t address, uint32_t *out);
bool dq_bus_write8(dq_bus *bus, uint32_t address, uint8_t value);
bool dq_bus_write16(dq_bus *bus, uint32_t address, uint16_t value);
bool dq_bus_write32(dq_bus *bus, uint32_t address, uint32_t value);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_MEMORY_H */
