/* SHA-256 (FIPS 180-4).
 *
 * Independent of the SHA-1 module: SHA-1 exists only as a provenance
 * fingerprint (ROM revision matching), while the in-app updater verifies that
 * the artifact it downloads to the SD card is the one the published manifest
 * names. That is an integrity check of the app's own package, not of game
 * data, and it must not share code with the ROM identity fingerprint.
 *
 * Like the rest of src/core this is libctru-free and host-tested; the update
 * module feeds it in chunks while streaming to SD, so it never buffers a whole
 * artifact in RAM.
 */
#ifndef DQIX3DS_SHA256_H
#define DQIX3DS_SHA256_H

#include <stddef.h>
#include <stdint.h>

#define DQ_SHA256_BYTES 32
#define DQ_SHA256_HEX 64

typedef struct dq_sha256_ctx {
    uint32_t state[8];
    uint64_t total_bytes;
    uint8_t block[64];
    size_t block_len;
} dq_sha256_ctx;

void dq_sha256_init(dq_sha256_ctx *ctx);
void dq_sha256_update(dq_sha256_ctx *ctx, const void *data, size_t size);
/* Writes the 32-byte digest; the context is not usable afterwards. */
void dq_sha256_final(dq_sha256_ctx *ctx, uint8_t out[DQ_SHA256_BYTES]);
void dq_sha256(const void *data, size_t size, uint8_t out[DQ_SHA256_BYTES]);

/* Lowercase hexadecimal, NUL-terminated (65 bytes including the terminator). */
void dq_sha256_hex(const void *data, size_t size,
                   char out[DQ_SHA256_HEX + 1]);
void dq_sha256_digest_hex(const uint8_t digest[DQ_SHA256_BYTES],
                          char out[DQ_SHA256_HEX + 1]);

#endif /* DQIX3DS_SHA256_H */
