#include "dqix3ds/memory.h"

#include <string.h>

static bool range_contains(uint32_t base, uint32_t size, uint32_t address,
                           unsigned width) {
    const uint64_t start = (uint64_t)address;
    const uint64_t end = start + (uint64_t)width;
    const uint64_t region_end = (uint64_t)base + (uint64_t)size;
    return start >= (uint64_t)base && end <= region_end;
}

static bool ranges_overlap(uint32_t first_base, uint32_t first_size,
                           uint32_t second_base, uint32_t second_size) {
    const uint64_t first_end = (uint64_t)first_base + first_size;
    const uint64_t second_end = (uint64_t)second_base + second_size;
    return (uint64_t)first_base < second_end &&
           (uint64_t)second_base < first_end;
}

static uint32_t load_le(const uint8_t *bytes, unsigned width) {
    uint32_t value = 0;
    for (unsigned i = 0; i < width; i++) {
        value |= (uint32_t)bytes[i] << (8u * i);
    }
    return value;
}

static void store_le(uint8_t *bytes, unsigned width, uint32_t value) {
    for (unsigned i = 0; i < width; i++) {
        bytes[i] = (uint8_t)(value >> (8u * i));
    }
}

static uint32_t width_mask(unsigned width) {
    return width == 4 ? UINT32_MAX : ((1u << (8u * width)) - 1u);
}

static bool naturally_aligned(uint32_t address, unsigned width) {
    return width == 1 || (address % width) == 0;
}

static const dq_bus_ram_alias *find_alias(const dq_bus *bus, uint32_t address,
                                          unsigned width) {
    for (uint32_t i = 0; i < bus->alias_count; i++) {
        const dq_bus_ram_alias *alias = &bus->alias[i];
        if (range_contains(alias->base, alias->size, address, width)) {
            return alias;
        }
    }
    return NULL;
}

static const dq_bus_ram_window *find_window(const dq_bus *bus,
                                             uint32_t address, unsigned width) {
    for (uint32_t i = 0; i < bus->window_count; i++) {
        const dq_bus_ram_window *window = &bus->window[i];
        if (range_contains(window->base, window->size, address, width)) {
            return window;
        }
    }
    return NULL;
}

static const dq_bus_io_region *find_io(const dq_bus *bus, uint32_t address,
                                        unsigned width) {
    for (uint32_t i = 0; i < bus->io_count; i++) {
        const dq_bus_io_region *region = &bus->io[i];
        if (range_contains(region->base, region->size, address, width)) {
            return region;
        }
    }
    return NULL;
}

static bool read_access(dq_bus *bus, uint32_t address, unsigned width,
                        uint32_t *out) {
    bus->read_count++;
    if (!out) {
        bus->fault_count++;
        return false;
    }

    if (range_contains(bus->ram_base, bus->ram_size, address, width)) {
        *out = load_le(bus->ram + (address - bus->ram_base), width);
        return true;
    }

    const dq_bus_ram_alias *alias = find_alias(bus, address, width);
    if (alias) {
        *out = load_le(bus->ram + alias->offset + (address - alias->base),
                       width);
        return true;
    }

    const dq_bus_ram_window *window = find_window(bus, address, width);
    if (window) {
        *out = load_le(window->ram + (address - window->base), width);
        return true;
    }

    if (!naturally_aligned(address, width)) {
        bus->fault_count++;
        return false;
    }

    const dq_bus_io_region *region = find_io(bus, address, width);
    if (!region || !region->read) {
        bus->fault_count++;
        return false;
    }
    *out = region->read(region->context, address, width) & width_mask(width);
    return true;
}

static bool write_access(dq_bus *bus, uint32_t address, unsigned width,
                         uint32_t value) {
    bus->write_count++;
    if (range_contains(bus->ram_base, bus->ram_size, address, width)) {
        store_le(bus->ram + (address - bus->ram_base), width, value);
        return true;
    }

    const dq_bus_ram_alias *alias = find_alias(bus, address, width);
    if (alias) {
        store_le(bus->ram + alias->offset + (address - alias->base), width,
                 value);
        return true;
    }

    const dq_bus_ram_window *window = find_window(bus, address, width);
    if (window) {
        store_le(window->ram + (address - window->base), width, value);
        return true;
    }

    if (!naturally_aligned(address, width)) {
        bus->fault_count++;
        return false;
    }

    const dq_bus_io_region *region = find_io(bus, address, width);
    if (!region || !region->write) {
        bus->fault_count++;
        return false;
    }
    region->write(region->context, address, value & width_mask(width), width);
    return true;
}

bool dq_bus_init(dq_bus *bus, void *ram, size_t ram_size, uint32_t ram_base) {
    if (!bus) {
        return false;
    }
    memset(bus, 0, sizeof *bus);
    if (!ram || ram_size == 0 || ram_size > UINT32_MAX) {
        return false;
    }
    if ((uint64_t)ram_base + (uint64_t)ram_size > 0x100000000ULL) {
        return false;
    }

    bus->ram = (uint8_t *)ram;
    bus->ram_base = ram_base;
    bus->ram_size = (uint32_t)ram_size;
    return true;
}

bool dq_bus_attach_io(dq_bus *bus, const dq_bus_io_region *region) {
    if (!bus || !bus->ram || !region || region->size == 0 ||
        (!region->read && !region->write)) {
        return false;
    }
    if ((uint64_t)region->base + (uint64_t)region->size > 0x100000000ULL) {
        return false;
    }
    if (ranges_overlap(bus->ram_base, bus->ram_size, region->base,
                       region->size)) {
        return false;
    }
    for (uint32_t i = 0; i < bus->io_count; i++) {
        if (ranges_overlap(bus->io[i].base, bus->io[i].size, region->base,
                           region->size)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < bus->alias_count; i++) {
        if (ranges_overlap(bus->alias[i].base, bus->alias[i].size,
                           region->base, region->size)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < bus->window_count; i++) {
        if (ranges_overlap(bus->window[i].base, bus->window[i].size,
                           region->base, region->size)) {
            return false;
        }
    }
    if (bus->io_count >= DQ_BUS_MAX_IO_REGIONS) {
        return false;
    }

    bus->io[bus->io_count++] = *region;
    return true;
}

bool dq_bus_attach_ram_alias(dq_bus *bus, uint32_t base, uint32_t size,
                             uint32_t offset) {
    if (!bus || !bus->ram || size == 0) {
        return false;
    }
    if ((uint64_t)base + (uint64_t)size > 0x100000000ULL) {
        return false;
    }
    if ((uint64_t)offset + (uint64_t)size > (uint64_t)bus->ram_size) {
        return false;
    }
    if (ranges_overlap(bus->ram_base, bus->ram_size, base, size)) {
        return false;
    }
    for (uint32_t i = 0; i < bus->alias_count; i++) {
        if (ranges_overlap(bus->alias[i].base, bus->alias[i].size, base,
                           size)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < bus->io_count; i++) {
        if (ranges_overlap(bus->io[i].base, bus->io[i].size, base, size)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < bus->window_count; i++) {
        if (ranges_overlap(bus->window[i].base, bus->window[i].size, base,
                           size)) {
            return false;
        }
    }
    if (bus->alias_count >= DQ_BUS_MAX_RAM_ALIASES) {
        return false;
    }

    dq_bus_ram_alias *alias = &bus->alias[bus->alias_count++];
    alias->base = base;
    alias->size = size;
    alias->offset = offset;
    return true;
}

bool dq_bus_attach_ram_window(dq_bus *bus, void *ram, size_t size,
                              uint32_t base) {
    if (!bus || !ram || size == 0 || size > UINT32_MAX) {
        return false;
    }
    if ((uint64_t)base + (uint64_t)size > 0x100000000ULL) {
        return false;
    }
    if (ranges_overlap(bus->ram_base, bus->ram_size, base, (uint32_t)size)) {
        return false;
    }
    for (uint32_t i = 0; i < bus->alias_count; i++) {
        if (ranges_overlap(bus->alias[i].base, bus->alias[i].size, base,
                           (uint32_t)size)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < bus->io_count; i++) {
        if (ranges_overlap(bus->io[i].base, bus->io[i].size, base,
                           (uint32_t)size)) {
            return false;
        }
    }
    for (uint32_t i = 0; i < bus->window_count; i++) {
        if (ranges_overlap(bus->window[i].base, bus->window[i].size, base,
                           (uint32_t)size)) {
            return false;
        }
    }
    if (bus->window_count >= DQ_BUS_MAX_RAM_WINDOWS) {
        return false;
    }

    dq_bus_ram_window *window = &bus->window[bus->window_count++];
    window->ram = (uint8_t *)ram;
    window->base = base;
    window->size = (uint32_t)size;
    return true;
}

bool dq_bus_read8(dq_bus *bus, uint32_t address, uint8_t *out) {
    if (!bus) {
        return false;
    }
    uint32_t value = 0;
    if (!read_access(bus, address, 1, &value)) {
        return false;
    }
    *out = (uint8_t)value;
    return true;
}

bool dq_bus_read16(dq_bus *bus, uint32_t address, uint16_t *out) {
    if (!bus) {
        return false;
    }
    uint32_t value = 0;
    if (!read_access(bus, address, 2, &value)) {
        return false;
    }
    *out = (uint16_t)value;
    return true;
}

bool dq_bus_read32(dq_bus *bus, uint32_t address, uint32_t *out) {
    if (!bus) {
        return false;
    }
    return read_access(bus, address, 4, out);
}

bool dq_bus_write8(dq_bus *bus, uint32_t address, uint8_t value) {
    return bus && write_access(bus, address, 1, value);
}

bool dq_bus_write16(dq_bus *bus, uint32_t address, uint16_t value) {
    return bus && write_access(bus, address, 2, value);
}

bool dq_bus_write32(dq_bus *bus, uint32_t address, uint32_t value) {
    return bus && write_access(bus, address, 4, value);
}
