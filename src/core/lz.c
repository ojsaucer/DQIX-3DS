#include "dqix3ds/lz.h"

const char *dq_lz_result_name(dq_lz_result result) {
    switch (result) {
    case DQ_LZ_OK: return "ok";
    case DQ_LZ_NULL: return "null";
    case DQ_LZ_EMPTY_INPUT: return "empty-input";
    case DQ_LZ_EMPTY_OUTPUT: return "empty-output";
    case DQ_LZ_OUTPUT_TOO_SMALL: return "output-too-small";
    case DQ_LZ_TRUNCATED_FLAGS: return "truncated-flags";
    case DQ_LZ_TRUNCATED_LITERAL: return "truncated-literal";
    case DQ_LZ_TRUNCATED_REFERENCE: return "truncated-reference";
    case DQ_LZ_BAD_REFERENCE: return "bad-reference";
    case DQ_LZ_UNBOUNDED: return "unbounded";
    }
    return "unknown";
}

bool dq_lz_blz_supported(void) {
    return false;
}

dq_lz_result dq_lz10_decompress(const uint8_t *src, size_t src_size,
                                uint8_t *dst, size_t dst_capacity,
                                size_t *written) {
    if (src == NULL || dst == NULL || written == NULL) {
        return DQ_LZ_NULL;
    }
    *written = 0;
    if (src_size == 0) {
        return DQ_LZ_EMPTY_INPUT;
    }
    if (dst_capacity == 0) {
        return DQ_LZ_EMPTY_OUTPUT;
    }
    if (dst_capacity > DQ_LZ10_MAX_OUTPUT) {
        return DQ_LZ_UNBOUNDED;
    }

    size_t in = 0;
    size_t out = 0;
    while (out < dst_capacity) {
        if (in >= src_size) {
            return DQ_LZ_TRUNCATED_FLAGS;
        }
        const uint8_t flags = src[in++];
        for (unsigned bit = 0; bit < 8 && out < dst_capacity; bit++) {
            if ((flags & (0x80u >> bit)) != 0u) {
                if (in + 2 > src_size) {
                    return DQ_LZ_TRUNCATED_REFERENCE;
                }
                const uint8_t first = src[in++];
                const uint8_t second = src[in++];
                const size_t distance =
                    (size_t)((first & 0x0Fu) << 8 | second) + 1u;
                const size_t length = (size_t)(first >> 4) + 3u;
                if (distance > out) {
                    return DQ_LZ_BAD_REFERENCE;
                }
                if (out + length > dst_capacity) {
                    return DQ_LZ_OUTPUT_TOO_SMALL;
                }
                /* Byte-wise on purpose: the source may overlap the bytes
                 * just written (distance 1 is a run), which is exactly how
                 * the format encodes a run. */
                for (size_t i = 0; i < length; i++) {
                    dst[out] = dst[out - distance];
                    out++;
                }
            } else {
                if (in >= src_size) {
                    return DQ_LZ_TRUNCATED_LITERAL;
                }
                dst[out++] = src[in++];
            }
        }
    }
    *written = out;
    return DQ_LZ_OK;
}
