#include "dqix3ds/savestate.h"

#include <string.h>

#include "dqix3ds/crc32.h"
#include "dqix3ds/guest_cpu.h"

/* One CPU word is 4 bytes; the ABI is 45 non-padding words. */
#define DQ_SAVESTATE_CPU_WORDS (DQ_CPU_ABI_BYTES / 4u)

static void put_u32(uint8_t *out, uint32_t value) {
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)(value >> 16);
    out[3] = (uint8_t)(value >> 24);
}

static uint32_t get_u32(const uint8_t *in) {
    return (uint32_t)in[0] | ((uint32_t)in[1] << 8) | ((uint32_t)in[2] << 16) |
           ((uint32_t)in[3] << 24);
}

static size_t bank_id_length(const dq_runtime *rt) {
    if (rt == NULL || rt->bank == NULL || rt->bank->id == NULL) {
        return 0;
    }
    size_t len = 0;
    while (rt->bank->id[len]) {
        len++;
        /* One byte past the maximum is enough to refuse: never scan an
         * unbounded string. */
        if (len > DQ_SAVESTATE_BANK_ID_MAX) {
            return len;
        }
    }
    return len;
}

/* Field-by-field, in declaration order, so host padding cannot leak into the
 * blob. */
static void store_cpu(uint8_t *out, const dq_guest_cpu *cpu) {
    unsigned word = 0;
    for (unsigned i = 0; i < DQ_CPU_REGISTER_COUNT; i++, word++) {
        put_u32(out + word * 4u, cpu->r[i]);
    }
    put_u32(out + word * 4u, cpu->cpsr);
    word++;
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++, word++) {
        put_u32(out + word * 4u, cpu->banked_sp[i]);
    }
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++, word++) {
        put_u32(out + word * 4u, cpu->banked_lr[i]);
    }
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++, word++) {
        put_u32(out + word * 4u, cpu->banked_spsr[i]);
    }
    for (unsigned i = 0; i < 5; i++, word++) {
        put_u32(out + word * 4u, cpu->r8_12_user[i]);
    }
    for (unsigned i = 0; i < 5; i++, word++) {
        put_u32(out + word * 4u, cpu->r8_12_fiq[i]);
    }
}

static void load_cpu(dq_guest_cpu *cpu, const uint8_t *in) {
    unsigned word = 0;
    for (unsigned i = 0; i < DQ_CPU_REGISTER_COUNT; i++, word++) {
        cpu->r[i] = get_u32(in + word * 4u);
    }
    cpu->cpsr = get_u32(in + word * 4u);
    word++;
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++, word++) {
        cpu->banked_sp[i] = get_u32(in + word * 4u);
    }
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++, word++) {
        cpu->banked_lr[i] = get_u32(in + word * 4u);
    }
    for (unsigned i = 0; i < DQ_CPU_BANK_COUNT; i++, word++) {
        cpu->banked_spsr[i] = get_u32(in + word * 4u);
    }
    for (unsigned i = 0; i < 5; i++, word++) {
        cpu->r8_12_user[i] = get_u32(in + word * 4u);
    }
    for (unsigned i = 0; i < 5; i++, word++) {
        cpu->r8_12_fiq[i] = get_u32(in + word * 4u);
    }
}

/* Compares two ids byte by byte. Not strcmp: the ABI link gate must not gain
 * an unexpected undefined symbol for a comparison this module can do. */
static bool id_equals(const char *a, const char *b) {
    if (a == NULL || b == NULL) {
        return false;
    }
    for (;; a++, b++) {
        if (*a != *b) {
            return false;
        }
        if (*a == '\0') {
            return true;
        }
    }
}

static const dq_generated_bank *find_bank(const dq_runtime *rt,
                                         const char *id, size_t len) {
    for (unsigned i = 0; i < rt->bank_count; i++) {
        const dq_generated_bank *bank = rt->banks[i];
        if (bank != NULL && bank->id != NULL) {
            size_t n = 0;
            while (bank->id[n] && n <= len) {
                n++;
            }
            if (n == len && id_equals(bank->id, id)) {
                return bank;
            }
        }
    }
    return NULL;
}

const char *dq_savestate_result_str(dq_savestate_result result) {
    switch (result) {
    case DQ_SAVESTATE_OK: return "ok";
    case DQ_SAVESTATE_NULL_RUNTIME: return "null-runtime";
    case DQ_SAVESTATE_NULL_OUTPUT: return "null-output";
    case DQ_SAVESTATE_OUTPUT_TOO_SMALL: return "output-too-small";
    case DQ_SAVESTATE_UNINITIALIZED_CPU: return "uninitialized-cpu";
    case DQ_SAVESTATE_BANK_ID_LONG: return "bank-id-long";
    case DQ_SAVESTATE_BAD_SIZE: return "bad-size";
    case DQ_SAVESTATE_BAD_MAGIC: return "bad-magic";
    case DQ_SAVESTATE_BAD_VERSION: return "bad-version";
    case DQ_SAVESTATE_BAD_FLAGS: return "bad-flags";
    case DQ_SAVESTATE_TRUNCATED: return "truncated";
    case DQ_SAVESTATE_TRAILING: return "trailing";
    case DQ_SAVESTATE_BAD_CRC: return "bad-crc";
    case DQ_SAVESTATE_BAD_CPU_STATE: return "bad-cpu-state";
    case DQ_SAVESTATE_UNKNOWN_BANK: return "unknown-bank";
    }
    return "unknown";
}

size_t dq_savestate_size(const dq_runtime *rt) {
    if (rt == NULL || rt->cpu == NULL) {
        return 0;
    }
    if (!dq_cpu_is_initialized(rt->cpu)) {
        return 0;
    }
    if (rt->return_depth > DQ_RUNTIME_RETURN_STACK_DEPTH) {
        return 0;
    }
    const size_t bank_len = bank_id_length(rt);
    if (bank_len > DQ_SAVESTATE_BANK_ID_MAX) {
        return 0;
    }
    return DQ_SAVESTATE_HEADER_BYTES + DQ_CPU_ABI_BYTES +
           (size_t)rt->return_depth * 4u + bank_len;
}

dq_savestate_result dq_savestate_write(const dq_runtime *rt, void *out,
                                       size_t cap, size_t *written) {
    if (rt == NULL || rt->cpu == NULL) {
        return DQ_SAVESTATE_NULL_RUNTIME;
    }
    if (out == NULL) {
        return DQ_SAVESTATE_NULL_OUTPUT;
    }
    if (!dq_cpu_is_initialized(rt->cpu)) {
        return DQ_SAVESTATE_UNINITIALIZED_CPU;
    }
    if (rt->return_depth > DQ_RUNTIME_RETURN_STACK_DEPTH) {
        return DQ_SAVESTATE_BAD_SIZE;
    }
    const size_t bank_len = bank_id_length(rt);
    if (bank_len > DQ_SAVESTATE_BANK_ID_MAX) {
        return DQ_SAVESTATE_BANK_ID_LONG;
    }

    const size_t payload = DQ_CPU_ABI_BYTES +
                           (size_t)rt->return_depth * 4u + bank_len;
    const size_t total = DQ_SAVESTATE_HEADER_BYTES + payload;
    if (cap < total) {
        if (written != NULL) {
            *written = total;
        }
        return DQ_SAVESTATE_OUTPUT_TOO_SMALL;
    }

    uint8_t *bytes = (uint8_t *)out;
    put_u32(bytes + 0x00, DQ_SAVESTATE_MAGIC);
    put_u32(bytes + 0x04, DQ_SAVESTATE_VERSION);
    put_u32(bytes + 0x08, DQ_SAVESTATE_FLAGS);
    put_u32(bytes + 0x0c, DQ_CPU_ABI_BYTES);
    put_u32(bytes + 0x10, (uint32_t)rt->return_depth);
    put_u32(bytes + 0x14, (uint32_t)bank_len);
    put_u32(bytes + 0x18, (uint32_t)payload);
    put_u32(bytes + 0x1c, (uint32_t)total);
    /* The CRC field itself is not part of the hashed bytes. */
    put_u32(bytes + 0x20, 0u);

    store_cpu(bytes + DQ_SAVESTATE_HEADER_BYTES, rt->cpu);
    uint8_t *p = bytes + DQ_SAVESTATE_HEADER_BYTES + DQ_CPU_ABI_BYTES;
    for (unsigned i = 0; i < rt->return_depth; i++, p += 4) {
        put_u32(p, rt->return_stack[i]);
    }
    if (bank_len > 0) {
        memcpy(p, rt->bank->id, bank_len);
    }

    const uint32_t crc = dq_crc32_update(
        dq_crc32(bytes, 0x20u), bytes + DQ_SAVESTATE_HEADER_BYTES, payload);
    put_u32(bytes + 0x20, crc);

    if (written != NULL) {
        *written = total;
    }
    return DQ_SAVESTATE_OK;
}

dq_savestate_result dq_savestate_read(dq_runtime *rt, const void *in,
                                      size_t size) {
    if (rt == NULL || rt->cpu == NULL) {
        return DQ_SAVESTATE_NULL_RUNTIME;
    }
    if (in == NULL) {
        return DQ_SAVESTATE_NULL_OUTPUT;
    }
    const uint8_t *bytes = (const uint8_t *)in;
    if (size < DQ_SAVESTATE_HEADER_BYTES) {
        return DQ_SAVESTATE_BAD_SIZE;
    }
    if (get_u32(bytes + 0x00) != DQ_SAVESTATE_MAGIC) {
        return DQ_SAVESTATE_BAD_MAGIC;
    }
    if (get_u32(bytes + 0x04) != DQ_SAVESTATE_VERSION) {
        return DQ_SAVESTATE_BAD_VERSION;
    }
    if (get_u32(bytes + 0x08) != DQ_SAVESTATE_FLAGS) {
        return DQ_SAVESTATE_BAD_FLAGS;
    }
    const uint32_t cpu_bytes = get_u32(bytes + 0x0c);
    const uint32_t depth = get_u32(bytes + 0x10);
    const uint32_t bank_len = get_u32(bytes + 0x14);
    const uint32_t payload = get_u32(bytes + 0x18);
    const uint32_t total = get_u32(bytes + 0x1c);
    if (cpu_bytes != DQ_CPU_ABI_BYTES ||
        depth > DQ_RUNTIME_RETURN_STACK_DEPTH ||
        bank_len > DQ_SAVESTATE_BANK_ID_MAX ||
        payload != cpu_bytes + depth * 4u + bank_len ||
        total != DQ_SAVESTATE_HEADER_BYTES + payload) {
        return DQ_SAVESTATE_BAD_SIZE;
    }
    if (size < total) {
        return DQ_SAVESTATE_TRUNCATED;
    }
    if (size > total) {
        return DQ_SAVESTATE_TRAILING;
    }
    const uint32_t stored_crc = get_u32(bytes + 0x20);
    const uint32_t crc = dq_crc32_update(
        dq_crc32(bytes, 0x20u), bytes + DQ_SAVESTATE_HEADER_BYTES, payload);
    if (crc != stored_crc) {
        return DQ_SAVESTATE_BAD_CRC;
    }

    /* Validate the complete reconstructed state before touching the runtime,
     * so every refusal leaves it unchanged. */
    dq_guest_cpu cpu;
    memset(&cpu, 0, sizeof cpu);
    load_cpu(&cpu, bytes + DQ_SAVESTATE_HEADER_BYTES);
    if (!dq_cpu_is_initialized(&cpu)) {
        return DQ_SAVESTATE_BAD_CPU_STATE;
    }

    const char *bank_id = (const char *)(bytes + DQ_SAVESTATE_HEADER_BYTES +
                                         DQ_CPU_ABI_BYTES +
                                         (size_t)depth * 4u);
    const dq_generated_bank *bank = NULL;
    if (bank_len > 0) {
        bank = find_bank(rt, bank_id, (size_t)bank_len);
        if (bank == NULL) {
            return DQ_SAVESTATE_UNKNOWN_BANK;
        }
    }

    *rt->cpu = cpu;
    rt->return_depth = depth;
    const uint8_t *stack = bytes + DQ_SAVESTATE_HEADER_BYTES +
                           DQ_CPU_ABI_BYTES;
    for (uint32_t i = 0; i < depth; i++) {
        rt->return_stack[i] = get_u32(stack + (size_t)i * 4u);
    }
    /* A saved run with no active bank restores none; the registrations stay,
     * so the caller selects one explicitly as before. */
    rt->bank = bank;
    return DQ_SAVESTATE_OK;
}
