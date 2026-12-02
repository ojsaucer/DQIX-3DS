/* Validation hashes. CRC-32 (IEEE 802.3, reflected) proves asset integrity;
 * FNV-1a names package entries because it is cheap and stable on ARM11. */
#ifndef DQIX3DS_CRC32_H
#define DQIX3DS_CRC32_H

#include <stddef.h>
#include <stdint.h>

uint32_t dq_crc32(const void *data, size_t size);
uint32_t dq_crc32_update(uint32_t crc, const void *data, size_t size);

/* Incremental FNV-1a 32-bit; seed with DQ_FNV1A_SEED. */
#define DQ_FNV1A_SEED 2166136261u
uint32_t dq_fnv1a(const void *data, size_t size);
uint32_t dq_fnv1a_update(uint32_t hash, const void *data, size_t size);
uint32_t dq_fnv1a_str(const char *text);

#endif /* DQIX3DS_CRC32_H */
