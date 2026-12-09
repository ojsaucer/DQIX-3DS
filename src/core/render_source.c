#include "dqix3ds/render_source.h"

#include <stdio.h>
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

bool dq_render_source_file(dq_render_source *source, const char *path) {
    if (source == NULL || path == NULL) {
        return false;
    }
    source->kind = DQ_RENDER_SOURCE_FILE;
    source->path = path;
    source->bus = NULL;
    source->addr = 0u;
    source->size = 0u;
    return true;
}

bool dq_render_source_guest(dq_render_source *source, dq_bus *bus,
                            uint32_t addr, size_t size) {
    if (source == NULL || bus == NULL || size == 0u) {
        return false;
    }
    source->kind = DQ_RENDER_SOURCE_GUEST;
    source->path = NULL;
    source->bus = bus;
    source->addr = addr;
    source->size = size;
    return true;
}

static uint8_t *read_file_source(const char *path, size_t max_size,
                                 size_t *size_out,
                                 dq_render_source_result *result) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        *result = DQ_RENDER_SOURCE_ERR_ARG;
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        *result = DQ_RENDER_SOURCE_ERR_ARG;
        return NULL;
    }
    const long size = ftell(file);
    rewind(file);
    if (size <= 0 || (max_size != 0u && (unsigned long)size > max_size)) {
        fclose(file);
        *result = DQ_RENDER_SOURCE_ERR_ARG;
        return NULL;
    }
    uint8_t *bytes = (uint8_t *)malloc((size_t)size);
    if (bytes == NULL) {
        fclose(file);
        *result = DQ_RENDER_SOURCE_ERR_ARG;
        return NULL;
    }
    if (fread(bytes, 1, (size_t)size, file) != (size_t)size) {
        free(bytes);
        fclose(file);
        *result = DQ_RENDER_SOURCE_ERR_ARG;
        return NULL;
    }
    fclose(file);
    *size_out = (size_t)size;
    *result = DQ_RENDER_SOURCE_OK;
    return bytes;
}

uint8_t *dq_render_source_read(const dq_render_source *source, size_t max_size,
                               size_t *size_out,
                               dq_render_source_result *result) {
    dq_render_source_result local = DQ_RENDER_SOURCE_ERR_ARG;
    uint8_t *bytes = NULL;
    size_t size = 0u;
    if (source != NULL && size_out != NULL) {
        if (source->kind == DQ_RENDER_SOURCE_FILE) {
            bytes = read_file_source(source->path, max_size, &size, &local);
        } else if (source->kind == DQ_RENDER_SOURCE_GUEST) {
            if (max_size != 0u && source->size > max_size) {
                local = DQ_RENDER_SOURCE_ERR_ARG;
            } else {
                size = source->size;
                bytes = (uint8_t *)malloc(size);
                if (bytes == NULL) {
                    local = DQ_RENDER_SOURCE_ERR_ARG;
                } else {
                    local = DQ_RENDER_SOURCE_OK;
                    for (size_t i = 0; i < size; ++i) {
                        if (!dq_bus_read8(source->bus,
                                          source->addr + (uint32_t)i,
                                          &bytes[i])) {
                            local = DQ_RENDER_SOURCE_ERR_BUS;
                            break;
                        }
                    }
                    if (local != DQ_RENDER_SOURCE_OK) {
                        free(bytes);
                        bytes = NULL;
                    }
                }
            }
        }
    }
    if (bytes != NULL) {
        *size_out = size;
    }
    if (result != NULL) {
        *result = local;
    }
    return bytes;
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
