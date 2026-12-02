#include "dqix3ds/sha1.h"

#include <string.h>

static uint32_t rol32(uint32_t value, unsigned bits) {
    return (value << bits) | (value >> (32u - bits));
}

static void sha1_block(dq_sha1_ctx *ctx, const uint8_t block[64]) {
    uint32_t w[80];
    for (unsigned i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               ((uint32_t)block[i * 4 + 3]);
    }
    for (unsigned i = 16; i < 80; i++) {
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    uint32_t a = ctx->state[0];
    uint32_t b = ctx->state[1];
    uint32_t c = ctx->state[2];
    uint32_t d = ctx->state[3];
    uint32_t e = ctx->state[4];

    for (unsigned i = 0; i < 80; i++) {
        uint32_t f;
        uint32_t k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCu;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6u;
        }
        const uint32_t tmp = rol32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rol32(b, 30);
        b = a;
        a = tmp;
    }

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
}

void dq_sha1_init(dq_sha1_ctx *ctx) {
    if (!ctx) {
        return;
    }
    ctx->state[0] = 0x67452301u;
    ctx->state[1] = 0xEFCDAB89u;
    ctx->state[2] = 0x98BADCFEu;
    ctx->state[3] = 0x10325476u;
    ctx->state[4] = 0xC3D2E1F0u;
    ctx->total_bytes = 0;
    ctx->block_len = 0;
}

void dq_sha1_update(dq_sha1_ctx *ctx, const void *data, size_t size) {
    if (!ctx || (!data && size != 0)) {
        return;
    }
    const uint8_t *p = (const uint8_t *)data;
    ctx->total_bytes += size;

    while (size > 0) {
        const size_t space = 64 - ctx->block_len;
        const size_t take = size < space ? size : space;
        memcpy(ctx->block + ctx->block_len, p, take);
        ctx->block_len += take;
        p += take;
        size -= take;
        if (ctx->block_len == 64) {
            sha1_block(ctx, ctx->block);
            ctx->block_len = 0;
        }
    }
}

void dq_sha1_final(dq_sha1_ctx *ctx, uint8_t out[20]) {
    if (!ctx || !out) {
        return;
    }
    const uint64_t bits = ctx->total_bytes * 8u;
    const uint8_t pad = 0x80u;
    uint8_t zero = 0;
    dq_sha1_update(ctx, &pad, 1);
    while (ctx->block_len != 56) {
        dq_sha1_update(ctx, &zero, 1);
    }
    uint8_t length_be[8];
    for (unsigned i = 0; i < 8; i++) {
        length_be[i] = (uint8_t)(bits >> (56 - i * 8));
    }
    dq_sha1_update(ctx, length_be, sizeof length_be);

    for (unsigned i = 0; i < 5; i++) {
        out[i * 4] = (uint8_t)(ctx->state[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        out[i * 4 + 3] = (uint8_t)(ctx->state[i]);
    }
}

void dq_sha1(const void *data, size_t size, uint8_t out[20]) {
    dq_sha1_ctx ctx;
    dq_sha1_init(&ctx);
    dq_sha1_update(&ctx, data, size);
    dq_sha1_final(&ctx, out);
}
