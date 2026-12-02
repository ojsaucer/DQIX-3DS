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
 */
#ifndef DQIX3DS_MEMORY_H
#define DQIX3DS_MEMORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_BUS_MAX_IO_REGIONS 8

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

typedef struct dq_bus {
    uint8_t *ram;
    uint32_t ram_base;
    uint32_t ram_size;
    dq_bus_io_region io[DQ_BUS_MAX_IO_REGIONS];
    uint32_t io_count;

    /* Every access attempt is counted, including failed attempts. */
    uint32_t read_count;
    uint32_t write_count;
    uint32_t fault_count;
} dq_bus;

/* Initializes an empty bus with one bounded RAM window. The caller owns the
 * storage and must keep it alive for the bus lifetime. Rejects NULL/zero RAM,
 * sizes that do not fit a 32-bit guest address space, and base+size overflow. */
bool dq_bus_init(dq_bus *bus, void *ram, size_t ram_size, uint32_t ram_base);

/* Adds an MMIO region. Regions must not overlap RAM or another IO region, must
 * be non-empty, must fit the 32-bit address space, and must have at least one
 * callback. The table is fixed-size; a full table rejects the new region. */
bool dq_bus_attach_io(dq_bus *bus, const dq_bus_io_region *region);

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
