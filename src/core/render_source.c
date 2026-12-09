#include "dqix3ds/render_source.h"

#include <stdlib.h>
#include <string.h>

const char *dq_render_source_name(dq_render_source_result result) {
    switch (result) {
    case DQ_RENDER_SOURCE_OK:
        return "ok";
    case DQ_RENDER_SOURCE_ERR_ARG:
        return "argument";
    case DQ_RENDER_SOURCE_ERR_BUS:
        return "bus";
    case DQ_RENDER_SOURCE_ERR_MISMATCH:
        return "mismatch";
    }
    return "unknown";
}

uint8_t *dq_render_guest_copy(dq_bus *bus, uint32_t addr, const uint8_t *bytes,
                              size_t size, dq_render_source_result *result) {
    dq_render_source_result local = DQ_RENDER_SOURCE_OK;
    if (bus == NULL || bytes == NULL || size == 0u) {
        local = DQ_RENDER_SOURCE_ERR_ARG;
    } else {
        /* Byte-wide writes: the bus models 8/16/32-bit accesses, and a model is
         * not necessarily word-aligned. */
        for (size_t i = 0; i < size; ++i) {
            if (!dq_bus_write8(bus, addr + (uint32_t)i, bytes[i])) {
                local = DQ_RENDER_SOURCE_ERR_BUS;
                break;
            }
        }
    }

    uint8_t *copy = NULL;
    if (local == DQ_RENDER_SOURCE_OK) {
        copy = (uint8_t *)malloc(size);
        if (copy == NULL) {
            local = DQ_RENDER_SOURCE_ERR_ARG;
        } else {
            for (size_t i = 0; i < size; ++i) {
                if (!dq_bus_read8(bus, addr + (uint32_t)i, &copy[i])) {
                    local = DQ_RENDER_SOURCE_ERR_BUS;
                    break;
                }
            }
            if (local == DQ_RENDER_SOURCE_OK &&
                memcmp(copy, bytes, size) != 0) {
                local = DQ_RENDER_SOURCE_ERR_MISMATCH;
            }
        }
    }

    if (local != DQ_RENDER_SOURCE_OK) {
        free(copy);
        copy = NULL;
    }
    if (result != NULL) {
        *result = local;
    }
    return copy;
}
