/* SHA-1: the identity function used by the DQIX decompilation and recompilation
 * projects for ROM revision matching (dqix_* .sha1 files, game.toml). It is not
 * used as a security primitive here, only as a stable provenance fingerprint. */
#ifndef DQIX3DS_SHA1_H
#define DQIX3DS_SHA1_H

#include <stddef.h>
#include <stdint.h>

typedef struct dq_sha1_ctx {
    uint32_t state[5];
    uint64_t total_bytes;
    uint8_t block[64];
    size_t block_len;
} dq_sha1_ctx;

void dq_sha1_init(dq_sha1_ctx *ctx);
void dq_sha1_update(dq_sha1_ctx *ctx, const void *data, size_t size);
void dq_sha1_final(dq_sha1_ctx *ctx, uint8_t out[20]);
void dq_sha1(const void *data, size_t size, uint8_t out[20]);

#endif /* DQIX3DS_SHA1_H */
