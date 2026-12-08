/* Read-only image windows (see the header for why).
 *
 * The bus routes an access here only inside the attached region, so `read` still
 * re-checks the range: the region's size and the image size can only differ if a
 * caller attached one window to two buses, and a wrong answer there would be a
 * silent one.
 */
#include "dqix3ds/rom_window.h"

#include <string.h>

static uint32_t io_read(void *context, uint32_t address, unsigned width) {
    dq_rom_window *window = (dq_rom_window *)context;
    uint32_t value = 0u;
    /* A refused access returns zero here because the bus IO callback has no
     * failure return; the refusal is counted and the bus fault is raised by the
     * caller through dq_bus_read*. */
    if (!dq_rom_window_read(window, address, width, &value)) {
        return 0u;
    }
    return value;
}

void dq_rom_window_init(dq_rom_window *window) {
    if (window) {
        memset(window, 0, sizeof *window);
    }
}

bool dq_rom_window_attach_memory(dq_rom_window *window, uint32_t base,
                                 const uint8_t *bytes, size_t size) {
    if (window == NULL || bytes == NULL || size == 0u) {
        return false;
    }
    if (size > 0xFFFFFFFFu || (uint64_t)base + (uint64_t)size > 0x100000000ull) {
        return false;
    }
    if (window->file != NULL || window->bytes != NULL) {
        /* One source at a time: a memory image must not silently shadow the
         * file a caller opened, nor replace an image already attached. */
        return false;
    }
    window->base = base;
    window->bytes = bytes;
    window->size = size;
    return true;
}

bool dq_rom_window_open(dq_rom_window *window, uint32_t base, const char *path,
                        size_t *out_size) {
    if (window == NULL || path == NULL || path[0] == '\0') {
        return false;
    }
    if (window->bytes != NULL || window->file != NULL) {
        return false;
    }
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    const long end = ftell(file);
    if (end <= 0) {
        fclose(file);
        return false;
    }
    if ((uint64_t)base + (uint64_t)end > 0x100000000ull) {
        fclose(file);
        return false;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    window->base = base;
    window->file = file;
    window->size = (size_t)end;
    if (out_size != NULL) {
        *out_size = window->size;
    }
    return true;
}

void dq_rom_window_close(dq_rom_window *window) {
    if (window == NULL) {
        return;
    }
    if (window->file != NULL) {
        fclose(window->file);
        window->file = NULL;
    }
    window->bytes = NULL;
    window->size = 0u;
}

bool dq_rom_window_present(const dq_rom_window *window) {
    return window != NULL && (window->bytes != NULL || window->file != NULL) &&
           window->size != 0u;
}

uint32_t dq_rom_window_base(const dq_rom_window *window) {
    return window != NULL ? window->base : 0u;
}

size_t dq_rom_window_size(const dq_rom_window *window) {
    return window != NULL ? window->size : 0u;
}

dq_rom_stats dq_rom_window_stats(const dq_rom_window *window) {
    dq_rom_stats stats;
    memset(&stats, 0, sizeof stats);
    if (window == NULL) {
        return stats;
    }
    stats.present = dq_rom_window_present(window);
    stats.base = window->base;
    stats.size = window->size > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)window->size;
    stats.reads = window->reads;
    stats.refused = window->refused;
    return stats;
}

bool dq_rom_window_read(dq_rom_window *window, uint32_t address, unsigned width,
                        uint32_t *out) {
    if (window == NULL || out == NULL) {
        return false;
    }
    if (width == 0u || width > 4u) {
        /* An impossible width is a refused access, not a caller mistake to be
         * silent about: the guest bus never asks for one. */
        window->refused++;
        return false;
    }
    if (!dq_rom_window_present(window)) {
        window->refused++;
        return false;
    }
    const uint64_t offset = (uint64_t)address - (uint64_t)window->base;
    if (address < window->base || offset + width > (uint64_t)window->size) {
        window->refused++;
        return false;
    }
    uint8_t bytes[4] = {0u, 0u, 0u, 0u};
    if (window->bytes != NULL) {
        memcpy(bytes, window->bytes + (size_t)offset, width);
    } else {
        if (fseek(window->file, (long)offset, SEEK_SET) != 0) {
            window->refused++;
            return false;
        }
        if (fread(bytes, 1u, width, window->file) != width) {
            window->refused++;
            return false;
        }
    }
    uint32_t value = 0u;
    for (unsigned i = 0; i < width; i++) {
        value |= (uint32_t)bytes[i] << (8u * i);
    }
    window->reads++;
    *out = value;
    return true;
}

bool dq_rom_window_attach_bus(dq_rom_window *window, dq_bus *bus) {
    if (window == NULL || bus == NULL || !dq_rom_window_present(window)) {
        return false;
    }
    if (window->size > 0xFFFFFFFFu) {
        return false;
    }
    dq_bus_io_region region;
    memset(&region, 0, sizeof region);
    region.base = window->base;
    region.size = (uint32_t)window->size;
    region.read = &io_read;
    region.write = NULL; /* read-only: a write is a refusal */
    region.context = window;
    return dq_bus_attach_io(bus, &region);
}
