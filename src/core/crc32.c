#include "dqix3ds/crc32.h"

#include <string.h>

uint32_t dq_crc32_update(uint32_t crc, const void *data, size_t size) {
    const uint8_t *p = (const uint8_t *)data;
    if (!p) {
        return crc;
    }
    crc = ~crc;
    while (size--) {
        crc ^= *p++;
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}

uint32_t dq_crc32(const void *data, size_t size) {
    return dq_crc32_update(0u, data, size);
}

uint32_t dq_fnv1a_update(uint32_t hash, const void *data, size_t size) {
    const uint8_t *p = (const uint8_t *)data;
    if (!p) {
        return hash;
    }
    while (size--) {
        hash ^= *p++;
        hash *= 16777619u;
    }
    return hash;
}

uint32_t dq_fnv1a(const void *data, size_t size) {
    return dq_fnv1a_update(DQ_FNV1A_SEED, data, size);
}

uint32_t dq_fnv1a_str(const char *text) {
    if (!text) {
        return DQ_FNV1A_SEED;
    }
    return dq_fnv1a_update(DQ_FNV1A_SEED, text, strlen(text));
}
