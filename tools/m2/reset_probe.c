/* Reset-path preflight: the real crt0's memory accesses, through the same bus
 * the runtime hands to generated code.
 *
 * This is not execution. This project has no instruction decoder; bodies come
 * from a generated bank. What the probe does prove is that every address the
 * ARM9 startup touches before its first `bl` is answered by the bus — the
 * uncached stacks are the same bytes as main RAM, and palette/OAM writes land
 * in real stores — and that entering 0x02000800 reaches the dispatch layer
 * instead of failing on I/O.
 *
 * The access list is the decoded entry body (docs/re/ARM9_ENTRY.md §1): one
 * representative access per distinct address, in program order.
 *
 *   build/host/reset_probe [--arm9 PATH]
 *
 * With --arm9 the image is loaded at 0x02000000 and the first instruction word
 * is checked against the documented `mov ip, #0x04000000`.
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/game_runtime.h"

#define ENTRY_PC 0x02000800u
#define ENTRY_IMMEDIATE 0x04000000u

/* `mov ip, #0x04000000` has more than one valid encoding: the immediate is an
 * 8-bit value rotated right by twice the rotate field, so {imm8=1, rot=3} and
 * {imm8=4, rot=4} both mean 0x04000000. Two assemblers disagree on which to
 * emit (the local dump uses 0xE3A0C301), so decode the immediate rather than
 * pinning one encoding. */
static uint32_t rotate_right(uint32_t value, unsigned amount) {
    amount &= 31u;
    return amount ? (value >> amount) | (value << (32u - amount)) : value;
}

static bool is_entry_mov(uint32_t word) {
    /* cond=E, 00111010 (mov immediate), Rd=ip(12). */
    if ((word & 0xFFFFF000u) != 0xE3A0C000u) {
        return false;
    }
    const unsigned rotate = (word >> 8) & 0xFu;
    const uint32_t imm8 = word & 0xFFu;
    return rotate_right(imm8, rotate * 2u) == ENTRY_IMMEDIATE;
}

typedef struct entry_access {
    uint32_t pc;
    uint32_t address;
    unsigned width;
    bool write;
    uint32_t value;
    const char *what;
} entry_access;

static const entry_access k_entry_accesses[] = {
    {0x02000800u, DQ_DS_REG_IME, 4u, true, 0x04000000u, "IME=0"},
    {0x02000808u, DQ_DS_REG_VCOUNT, 2u, false, 0u, "VCOUNT wait"},
    {0x02000874u, 0x027E0000u, 4u, true, 0u, "clear stack block (first word)"},
    {0x02000874u, 0x027E3FFCu, 4u, true, 0u, "clear stack block (last word)"},
    {0x02000884u, 0x05000000u, 4u, true, 0u, "clear palette RAM"},
    {0x02000894u, 0x07000000u, 4u, true, 0u, "clear OAM"},
    /* The clear loop's last word, through each device's +0x400 mirror. */
    {0x02000884u, 0x050003FCu, 4u, true, 0u, "clear palette RAM (last word)"},
    {0x02000894u, 0x070003FCu, 4u, true, 0u, "clear OAM (last word)"},
    {0x020008F0u, 0x027FFF9Cu, 4u, true, 0u, "store 0 at 0x027FFF9C"},
    {0x02000904u, 0x027E3FFCu, 4u, true, 0x01FF8000u, "store 0x01FF8000"},
};

static const unsigned k_entry_access_count =
    (unsigned)(sizeof k_entry_accesses / sizeof k_entry_accesses[0]);

/* A bank that declares one entry and resolves nothing: it exists only so the
 * entry attempt reaches the runtime's dispatch layer and records the miss that
 * the real bank (which has no reset-path row) would record. No generated code
 * runs. */
static bool miss_lookup(void *context, uint32_t addr, unsigned thumb,
                        void (**out_fn)(void)) {
    (void)context;
    (void)addr;
    (void)thumb;
    (void)out_fn;
    return false;
}

static const dq_generated_bank k_miss_bank = {"probe-miss", miss_lookup, NULL,
                                              1u};

static bool run_access(dq_bus *bus, const entry_access *access, uint32_t *out) {
    *out = 0u;
    switch (access->width) {
    case 1u:
        if (access->write) {
            return dq_bus_write8(bus, access->address, (uint8_t)access->value);
        }
        {
            uint8_t value = 0u;
            if (!dq_bus_read8(bus, access->address, &value)) {
                return false;
            }
            *out = value;
            return true;
        }
    case 2u:
        if (access->write) {
            return dq_bus_write16(bus, access->address, (uint16_t)access->value);
        }
        {
            uint16_t value = 0u;
            if (!dq_bus_read16(bus, access->address, &value)) {
                return false;
            }
            *out = value;
            return true;
        }
    case 4u:
        if (access->write) {
            return dq_bus_write32(bus, access->address, access->value);
        }
        return dq_bus_read32(bus, access->address, out);
    default:
        return false;
    }
}

static int load_image(const char *path) {
    static uint8_t image[DQ_GAME_RAM_SIZE];
    FILE *file = fopen(path, "rb");
    if (!file) {
        perror(path);
        return 0;
    }
    const size_t size = fread(image, 1, sizeof image, file);
    const bool failed = ferror(file) != 0;
    fclose(file);
    if (failed || size == 0u) {
        fprintf(stderr, "error: could not read %s\n", path);
        return 0;
    }
    if (!dq_game_runtime_load_image(image, size)) {
        fprintf(stderr, "error: image of %zu bytes does not fit guest RAM\n",
                size);
        return 0;
    }
    uint32_t word = 0u;
    if (!dq_bus_read32(dq_game_runtime_bus(), ENTRY_PC, &word)) {
        fprintf(stderr, "error: entry 0x%08X is outside the loaded window\n",
                ENTRY_PC);
        return 0;
    }
    printf("reset image=%s bytes=%zu entry_word=0x%08X expect=mov_ip_0x%08X %s\n",
           path, size, word, ENTRY_IMMEDIATE,
           is_entry_mov(word) ? "ok" : "mismatch");
    return is_entry_mov(word) ? 1 : -1;
}

int main(int argc, char **argv) {
    const char *arm9 = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--arm9") == 0 && i + 1 < argc) {
            arm9 = argv[++i];
        } else {
            fprintf(stderr, "usage: reset_probe [--arm9 PATH]\n");
            return 2;
        }
    }

    if (!dq_game_runtime_init()) {
        fprintf(stderr, "error: game runtime init failed\n");
        return 1;
    }
    dq_bus *bus = dq_game_runtime_bus();
    dq_ds_io *io = dq_game_runtime_io();
    if (!bus || !io) {
        fprintf(stderr, "error: runtime is not ready after init\n");
        return 1;
    }

    bool pass = true;
    if (arm9) {
        const int loaded = load_image(arm9);
        if (loaded == 0) {
            return 1;
        }
        pass = loaded > 0;
    } else {
        printf("reset image=none entry_word=none\n");
    }

    printf("reset bus ram=0x%08X+0x%X mirrors=%u io=%u\n", (unsigned)bus->ram_base,
           (unsigned)bus->ram_size, (unsigned)bus->alias_count,
           (unsigned)bus->io_count);

    unsigned ok = 0;
    unsigned faults = 0;
    uint32_t first_unmapped = 0u;
    for (unsigned i = 0; i < k_entry_access_count; i++) {
        const entry_access *access = &k_entry_accesses[i];
        uint32_t value = 0u;
        const bool good = run_access(bus, access, &value);
        if (good) {
            ok++;
            if (access->write) {
                printf("reset access pc=0x%08X %s ok\n", (unsigned)access->pc,
                       access->what);
            } else {
                printf("reset access pc=0x%08X %s ok value=0x%04X\n",
                       (unsigned)access->pc, access->what, (unsigned)value);
            }
        } else {
            faults++;
            if (first_unmapped == 0u) {
                first_unmapped = access->address;
            }
            printf("reset access pc=0x%08X %s fault 0x%08X\n",
                   (unsigned)access->pc, access->what,
                   (unsigned)access->address);
        }
    }

    /* The mirror must be the same storage, not a copy: the last stack word was
     * written through 0x027E3FFC and must read back at 0x023E3FFC. */
    uint32_t mirrored = 0u;
    uint32_t primary = 0u;
    const bool alias_ok = dq_bus_read32(bus, 0x027E3FFCu, &mirrored) &&
                          dq_bus_read32(bus, 0x023E3FFCu, &primary) &&
                          mirrored == primary && mirrored == 0x01FF8000u;
    printf("reset alias 0x027E3FFC->0x023E3FFC value=0x%08X %s\n",
           (unsigned)mirrored, alias_ok ? "ok" : "mismatch");

    /* Enter the real entry. No bank in this project has a row for the reset
     * path, so the honest result is a dispatch fault at 0x02000800 - reached
     * through the dispatch layer, not through a missing address. */
    if (!dq_game_runtime_register_bank(&k_miss_bank)) {
        fprintf(stderr, "error: could not register the probe bank\n");
        return 1;
    }
    const bool entered = dq_game_runtime_enter(ENTRY_PC);
    dq_runtime *runtime = dq_game_runtime_state();
    const char *result = "returned";
    if (!entered) {
        if (runtime->fault == DQ_RUNTIME_FAULT_DISPATCH) {
            result = "dispatch-fault";
        } else if (runtime->fault == DQ_RUNTIME_FAULT_BUS) {
            result = "bus-fault";
        } else {
            result = "stopped";
        }
    }
    printf("reset entry pc=0x%08X result=%s fault_pc=0x%08X\n",
           (unsigned)ENTRY_PC, result, (unsigned)runtime->fault_pc);

    printf("reset io ime=%u reads=%u writes=%u ignored=%u\n",
           (unsigned)io->ime, (unsigned)io->reads, (unsigned)io->writes,
           (unsigned)io->ignored_writes);
    if (first_unmapped != 0u) {
        printf("reset first_unmapped=0x%08X\n", (unsigned)first_unmapped);
    } else {
        printf("reset first_unmapped=none\n");
    }
    printf("reset ok=%u fault=%u\n", ok, faults);

    pass = pass && ok == k_entry_access_count && faults == 0u &&
           first_unmapped == 0u && alias_ok &&
           strcmp(result, "dispatch-fault") == 0 &&
           runtime->fault_pc == ENTRY_PC;
    printf("reset state=%s\n", pass ? "preflight" : "unexpected");
    return pass ? 0 : 1;
}
