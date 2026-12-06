#include "dqix3ds/report_digest.h"

#include <string.h>

static void put_u32_le(uint8_t out[4], uint32_t value) {
    out[0] = (uint8_t)(value & 0xFFu);
    out[1] = (uint8_t)((value >> 8) & 0xFFu);
    out[2] = (uint8_t)((value >> 16) & 0xFFu);
    out[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static void put_u16_le(uint8_t out[2], uint16_t value) {
    out[0] = (uint8_t)(value & 0xFFu);
    out[1] = (uint8_t)((value >> 8) & 0xFFu);
}

/* Bytewise little-endian read, so the digest never depends on the host's
 * endianness or on the alignment of the guest window. */
static uint32_t read_u32_le(const uint8_t *src) {
    return (uint32_t)src[0] | ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) | ((uint32_t)src[3] << 24);
}

static void finish(dq_sha256_ctx *ctx, char out[DQ_SHA256_HEX + 1]) {
    uint8_t digest[DQ_SHA256_BYTES];
    dq_sha256_final(ctx, digest);
    dq_sha256_digest_hex(digest, out);
}

static void empty_out(char *out) {
    if (out != NULL) {
        out[0] = '\0';
    }
}

/* ARM defines exactly these mode bits in CPSR[4:0]. Anything else (mode 0 from
 * a zeroed state, an unallocated encoding) means the state was never
 * initialized, so its digest would name nothing. */
static bool mode_is_defined(uint32_t cpsr) {
    switch (cpsr & DQ_CPSR_MODE_MASK) {
    case DQ_CPU_MODE_USER:
    case DQ_CPU_MODE_FIQ:
    case DQ_CPU_MODE_IRQ:
    case DQ_CPU_MODE_SUPERVISOR:
    case DQ_CPU_MODE_ABORT:
    case DQ_CPU_MODE_UNDEFINED:
    case DQ_CPU_MODE_SYSTEM:
        return true;
    default:
        return false;
    }
}

const char *dq_digest_result_str(dq_digest_result result) {
    switch (result) {
    case DQ_DIGEST_OK:
        return "ok";
    case DQ_DIGEST_NULL_OUTPUT:
        return "null-output";
    case DQ_DIGEST_NO_CPU:
        return "no-cpu";
    case DQ_DIGEST_NO_MEMORY:
        return "no-memory";
    case DQ_DIGEST_NO_PIXELS:
        return "no-pixels";
    default:
        return "unknown";
    }
}

bool dq_report_digest_hex_ok(const char *hex) {
    if (hex == NULL) {
        return false;
    }
    for (size_t i = 0; i < DQ_SHA256_HEX; i++) {
        const char c = hex[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return hex[DQ_SHA256_HEX] == '\0';
}

dq_digest_result dq_report_digest_cpu(const dq_guest_cpu *cpu,
                                     char out[DQ_SHA256_HEX + 1]) {
    if (out == NULL) {
        return DQ_DIGEST_NULL_OUTPUT;
    }
    empty_out(out);
    if (cpu == NULL || !mode_is_defined(cpu->cpsr)) {
        return DQ_DIGEST_NO_CPU;
    }

    dq_sha256_ctx ctx;
    dq_sha256_init(&ctx);
    uint8_t le[4];
    /* The ABI field order from guest_cpu.h; never the host struct bytes. */
    for (unsigned i = 0; i < DQ_CPU_REGISTER_COUNT; i++) {
        put_u32_le(le, cpu->r[i]);
        dq_sha256_update(&ctx, le, sizeof le);
    }
    put_u32_le(le, cpu->cpsr);
    dq_sha256_update(&ctx, le, sizeof le);
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++) {
        put_u32_le(le, cpu->banked_sp[i]);
        dq_sha256_update(&ctx, le, sizeof le);
    }
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++) {
        put_u32_le(le, cpu->banked_lr[i]);
        dq_sha256_update(&ctx, le, sizeof le);
    }
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++) {
        put_u32_le(le, cpu->banked_spsr[i]);
        dq_sha256_update(&ctx, le, sizeof le);
    }
    for (unsigned i = 0; i < 5u; i++) {
        put_u32_le(le, cpu->r8_12_user[i]);
        dq_sha256_update(&ctx, le, sizeof le);
    }
    for (unsigned i = 0; i < 5u; i++) {
        put_u32_le(le, cpu->r8_12_fiq[i]);
        dq_sha256_update(&ctx, le, sizeof le);
    }
    finish(&ctx, out);
    return DQ_DIGEST_OK;
}

dq_digest_result dq_report_digest_memory(const void *ram, size_t bytes,
                                        char out[DQ_SHA256_HEX + 1]) {
    if (out == NULL) {
        return DQ_DIGEST_NULL_OUTPUT;
    }
    empty_out(out);
    const size_t word_count = bytes / 4u;
    if (ram == NULL || word_count == 0u) {
        return DQ_DIGEST_NO_MEMORY;
    }

    dq_sha256_ctx ctx;
    dq_sha256_init(&ctx);
    const uint8_t *base = (const uint8_t *)ram;
    uint8_t le[4];
    for (size_t word = 0; word < word_count; word += 16u) {
        put_u32_le(le, read_u32_le(base + word * 4u));
        dq_sha256_update(&ctx, le, sizeof le);
    }
    finish(&ctx, out);
    return DQ_DIGEST_OK;
}

dq_digest_result dq_report_digest_rgb565(const uint16_t *pixels, size_t count,
                                        char out[DQ_SHA256_HEX + 1]) {
    if (out == NULL) {
        return DQ_DIGEST_NULL_OUTPUT;
    }
    empty_out(out);
    if (pixels == NULL || count == 0u) {
        return DQ_DIGEST_NO_PIXELS;
    }

    dq_sha256_ctx ctx;
    dq_sha256_init(&ctx);
    uint8_t le[2];
    for (size_t i = 0; i < count; i++) {
        put_u16_le(le, pixels[i]);
        dq_sha256_update(&ctx, le, sizeof le);
    }
    finish(&ctx, out);
    return DQ_DIGEST_OK;
}
