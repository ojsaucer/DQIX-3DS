/* Whole-image opcode census (M2-174).
 *
 * The interpreter reports the class it refuses, but only for instructions it
 * actually reaches. The reset walk reaches one prefix, the boundary trace one
 * continuation, and the class coverage tool one fixture per class. Nothing
 * asked the whole image what it contains, so an encoding outside the subset
 * could wait until hardware to be discovered.
 *
 * This tool answers that question by decoding every 4-byte word of an image
 * through `dq_interp_step()` itself. There is no second decoder here on
 * purpose: if the tool had its own instruction masks, the tool and the
 * interpreter could disagree, and the census would describe a machine nobody
 * ships.
 *
 * The interpreter executes as it decodes and has no decode-only entry point,
 * so each word is run in a throwaway sandbox:
 *
 *   - one 128 MiB guest window at 0x02000000 holds the image and a scratch
 *     area; every ordinary load/store in the image therefore stays mapped;
 *   - a fresh CPU per word, all registers pointing into the scratch area, the
 *     PC at the word's own address, and the condition flags set so the
 *     instruction's own condition passes (otherwise the interpreter skips it
 *     as an executed instruction and its class is never decoded);
 *   - one `dq_interp_step` call, then the CPU is discarded.
 *
 * The sandbox is not the DS memory map and is not a memory model. Register
 * values and the non-condition flags are arbitrary; only the class verdict is
 * meaningful. `bus=<n>` counts words whose single step hit an unmapped address
 * (a negative offset from a register, for example): those words are neither
 * proven supported nor proven refused, so they are excluded from both and
 * reported instead of rounded into a class.
 *
 * The sweep is **linear**. An image's literal pools, jump tables and strings
 * decode as instructions too, so a refused address is a candidate, not code,
 * until it is triaged; `limit=` says so on every run and `--code-list` lets a
 * caller restrict the sweep to addresses another tool (the closure walk, the
 * reset trace) already proved executable.
 *
 * Only SWI is identified at the encoding level, and only because bits 27-24 =
 * 0xF is the architecture's own SWI encoding rather than a decode decision.
 * The interpreter has no SWI class, so every SWI site is reported both as an
 * encoding count (here) and in the refusal table under whatever class the
 * interpreter returns for it (`coprocessor` today, because SWI shares bits
 * 27-25 = 111 with that space). A linear sweep counts data words that happen
 * to carry that encoding, so the numbers are a candidate list, not a program
 * inventory.
 *
 * It prints addresses and class names only: never an instruction word, a
 * string or any byte of the image, following interp_coverage's policy.
 *
 * Status: host-only evidence. Not a hardware run, not a DS timing model.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/guest_interp.h"
#include "dqix3ds/memory.h"
#include "dqix3ds/sha1.h"

#define RAM_BASE 0x02000000u
#define RAM_BYTES (128u * 1024u * 1024u)
#define SCRATCH_BASE 0x03000000u
#define SCRATCH_SP 0x04000000u
#define SCRATCH_LR (SCRATCH_BASE + 0x10u)

#define MAX_IMAGES 64u
#define MAX_CLASSES 24u
#define SWI_SLOTS 131072u /* power of two, keyed by the 24-bit imm24 */
#define DEFAULT_MAX_REPORT 20u
#define DEFAULT_LOAD 0x02000000u

typedef struct image_spec {
    const char *path;
    uint32_t load;
} image_spec;

typedef struct class_row {
    const char *name;
    uint32_t count;
    uint32_t first;
} class_row;

typedef struct swi_row {
    uint32_t number;
    uint32_t count;
    uint32_t first;
} swi_row;

static uint8_t *g_ram;
static dq_bus g_bus;
static swi_row g_swi[SWI_SLOTS];
static uint32_t g_swi_sites;
static bool g_swi_overflow;

static void hex20(const uint8_t digest[20], char out[41]) {
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < 20u; i++) {
        out[i * 2u] = digits[digest[i] >> 4];
        out[i * 2u + 1u] = digits[digest[i] & 0xFu];
    }
    out[40] = '\0';
}

static const char *base_name(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *back = strrchr(path, '\\');
    if (back != NULL && (slash == NULL || back > slash)) {
        slash = back;
    }
    return slash != NULL ? slash + 1 : path;
}

/* Reads the whole file. Returns false with a printed reason on any error. */
static bool read_file(const char *path, uint8_t **data, size_t *size) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        printf("opcode-census: refused=file-open path=%s\n", path);
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        printf("opcode-census: refused=file-seek path=%s\n", path);
        return false;
    }
    const long length = ftell(file);
    if (length <= 0) {
        fclose(file);
        printf("opcode-census: refused=file-size path=%s\n", path);
        return false;
    }
    rewind(file);
    uint8_t *buffer = malloc((size_t)length);
    if (buffer == NULL) {
        fclose(file);
        printf("opcode-census: refused=file-memory path=%s\n", path);
        return false;
    }
    const size_t got = fread(buffer, 1, (size_t)length, file);
    const int failed = ferror(file);
    fclose(file);
    if (failed || got != (size_t)length) {
        free(buffer);
        printf("opcode-census: refused=file-read path=%s\n", path);
        return false;
    }
    *data = buffer;
    *size = got;
    return true;
}

static uint32_t load_word(const uint8_t *image, size_t offset) {
    return (uint32_t)image[offset] | ((uint32_t)image[offset + 1u] << 8) |
           ((uint32_t)image[offset + 2u] << 16) |
           ((uint32_t)image[offset + 3u] << 24);
}

/* SWI is `cond 1111 imm24` with a conditional top nibble; cond 1111 is the
 * unconditional/undefined space on ARMv5 and is not an SWI. */
static bool swi_number(uint32_t word, uint32_t *number) {
    if (((word >> 28) & 0xFu) == 0xFu) {
        return false;
    }
    if (((word >> 24) & 0xFu) != 0xFu) {
        return false;
    }
    *number = word & 0xFFFFFFu;
    return true;
}

/* Condition flags that make the instruction's own condition true. This is CPU
 * state construction, not a class decision: the condition field is
 * architectural and the interpreter still decides what the instruction is. */
static uint32_t condition_flags(uint32_t word) {
    uint32_t flags = 0u;
    switch (word >> 28) {
    case 0x0u: flags = DQ_CPSR_Z_BIT; break;                 /* EQ */
    case 0x1u: break;                                        /* NE: Z=0 */
    case 0x2u: flags = DQ_CPSR_C_BIT; break;                 /* CS */
    case 0x3u: break;                                        /* CC: C=0 */
    case 0x4u: flags = DQ_CPSR_N_BIT; break;                 /* MI */
    case 0x5u: break;                                        /* PL: N=0 */
    case 0x6u: flags = DQ_CPSR_V_BIT; break;                 /* VS */
    case 0x7u: break;                                        /* VC: V=0 */
    case 0x8u: flags = DQ_CPSR_C_BIT; break;                 /* HI: C=1,Z=0 */
    case 0x9u: flags = DQ_CPSR_Z_BIT; break;                 /* LS: Z=1 */
    case 0xAu: break;                                        /* GE: N=V=0 */
    case 0xBu: flags = DQ_CPSR_N_BIT; break;                 /* LT: N=1,V=0 */
    case 0xCu: break;                                        /* GT: N=V=Z=0 */
    case 0xDu: flags = DQ_CPSR_Z_BIT; break;                 /* LE: Z=1 */
    case 0xEu: break;                                        /* AL */
    default: break;                                          /* cond 1111 */
    }
    return flags;
}

static void swi_reset(void) {
    memset(g_swi, 0, sizeof g_swi);
    g_swi_sites = 0u;
    g_swi_overflow = false;
}

static void swi_note(uint32_t number, uint32_t address) {
    uint32_t slot = (number * 2654435761u) & (SWI_SLOTS - 1u);
    for (unsigned probe = 0; probe < 64u; probe++) {
        if (g_swi[slot].count == 0u) {
            g_swi[slot].number = number;
            g_swi[slot].count = 1u;
            g_swi[slot].first = address;
            g_swi_sites++;
            return;
        }
        if (g_swi[slot].number == number) {
            g_swi[slot].count++;
            g_swi_sites++;
            return;
        }
        slot = (slot + 1u) & (SWI_SLOTS - 1u);
    }
    g_swi_overflow = true;
}

static int compare_u32(const void *a, const void *b) {
    const uint32_t x = *(const uint32_t *)a;
    const uint32_t y = *(const uint32_t *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static void swi_print(unsigned max_report) {
    uint32_t *names = malloc(sizeof(uint32_t) * SWI_SLOTS);
    if (names == NULL) {
        return;
    }
    unsigned used = 0u;
    for (unsigned i = 0; i < SWI_SLOTS; i++) {
        if (g_swi[i].count != 0u) {
            names[used++] = g_swi[i].number;
        }
    }
    qsort(names, used, sizeof *names, compare_u32);
    unsigned printed = 0u;
    for (unsigned i = 0; i < used && printed < max_report; i++) {
        for (unsigned slot = 0; slot < SWI_SLOTS; slot++) {
            if (g_swi[slot].count != 0u &&
                g_swi[slot].number == names[i]) {
                printf("opcode-census: swi number=0x%06X count=%u at=0x%08X\n",
                       names[i], (unsigned)g_swi[slot].count,
                       (unsigned)g_swi[slot].first);
                printed++;
                break;
            }
        }
    }
    if (used > printed) {
        printf("opcode-census: swi more-numbers=%u\n",
               (unsigned)(used - printed));
    }
    if (g_swi_overflow) {
        printf("opcode-census: swi overflow=1\n");
    }
    free(names);
}

static unsigned class_slot(class_row *rows, unsigned *count, const char *name) {
    for (unsigned i = 0; i < *count; i++) {
        if (rows[i].name != NULL && strcmp(rows[i].name, name) == 0) {
            return i;
        }
    }
    if (*count >= MAX_CLASSES) {
        return MAX_CLASSES - 1u;
    }
    rows[*count].name = name;
    rows[*count].count = 0u;
    rows[*count].first = 0u;
    (*count)++;
    return *count - 1u;
}

/* One word, one throwaway CPU. Returns the interpreter's result and, for a
 * refusal, the class name it reported. */
static dq_interp_result census_word(uint32_t address, uint32_t word,
                                    const char **detail) {
    *detail = NULL;
    if (!dq_bus_write32(&g_bus, address, word)) {
        return DQ_INTERP_FAULT_BUS;
    }
    static dq_guest_cpu cpu;
    if (!dq_cpu_init(&cpu)) {
        return DQ_INTERP_FAULT_UNIMPLEMENTED;
    }
    for (unsigned i = 0; i < 13u; i++) {
        cpu.r[i] = SCRATCH_BASE;
    }
    cpu.r[13] = SCRATCH_SP;
    cpu.r[14] = SCRATCH_LR;
    cpu.r[15] = address;
    cpu.cpsr |= condition_flags(word);
    static dq_interp it;
    if (!dq_interp_init(&it, &cpu, &g_bus)) {
        return DQ_INTERP_FAULT_UNIMPLEMENTED;
    }
    const dq_interp_result result = dq_interp_step(&it);
    *detail = it.detail;
    return result;
}

/* Sweeps one image. Returns 0 on success, non-zero on a refusal or an
 * internal inconsistency. */
static int sweep(const image_spec *spec, const uint32_t *code_list,
                 size_t code_count, unsigned max_report) {
    uint8_t *image = NULL;
    size_t size = 0;
    if (!read_file(spec->path, &image, &size)) {
        return 2;
    }
    if (spec->load < RAM_BASE ||
        (uint64_t)spec->load + size > (uint64_t)RAM_BASE + RAM_BYTES) {
        printf("opcode-census: refused=image-window load=0x%08X bytes=%zu\n",
               spec->load, size);
        free(image);
        return 2;
    }
    const size_t base_offset = (size_t)(spec->load - RAM_BASE);
    memcpy(g_ram + base_offset, image, size);

    uint8_t digest[20];
    dq_sha1(image, size, digest);
    char sha[41];
    hex20(digest, sha);

    class_row rows[MAX_CLASSES];
    unsigned class_count = 0u;
    swi_reset();

    uint32_t words = 0u;
    uint32_t supported = 0u;
    uint32_t refused = 0u;
    uint32_t bus = 0u;
    uint32_t reported = 0u;

    printf("opcode-census: swept source=%s image=%s load=0x%08X\n",
           base_name(spec->path), sha, spec->load);

    const size_t count = code_count > 0u ? code_count : (size / 4u);
    for (size_t i = 0; i < count; i++) {
        uint32_t address;
        if (code_count > 0u) {
            address = code_list[i];
            const uint64_t offset64 = (uint64_t)address - spec->load;
            if (address < spec->load || offset64 + 4u > size ||
                (address & 3u) != 0u) {
                printf("opcode-census: refused=code-list-address "
                       "at=0x%08X image=%s\n", address, sha);
                free(image);
                return 2;
            }
        } else {
            if ((i + 1u) * 4u > size) {
                break;
            }
            address = spec->load + (uint32_t)(i * 4u);
        }
        const size_t offset = (size_t)(address - spec->load);
        const uint32_t word = load_word(image, offset);

        uint32_t number = 0u;
        if (swi_number(word, &number)) {
            swi_note(number, address);
        }

        const char *detail = NULL;
        const dq_interp_result result = census_word(address, word, &detail);
        words++;
        if (result == DQ_INTERP_OK || result == DQ_INTERP_STOP) {
            supported++;
        } else if (result == DQ_INTERP_FAULT_BUS) {
            bus++;
        } else {
            refused++;
            const char *name = detail != NULL ? detail : "unknown";
            const unsigned slot = class_slot(rows, &class_count, name);
            if (rows[slot].count == 0u) {
                rows[slot].first = address;
            }
            rows[slot].count++;
        }
    }

    printf("opcode-census: image=%s words=%u supported=%u refused=%u "
           "bus=%u swi=%u\n",
           sha, (unsigned)words, (unsigned)supported, (unsigned)refused,
           (unsigned)bus, (unsigned)g_swi_sites);
    for (unsigned i = 0; i < class_count; i++) {
        printf("opcode-census: refused class=%s count=%u\n",
               rows[i].name, (unsigned)rows[i].count);
    }
    for (unsigned i = 0; i < class_count && reported < max_report; i++) {
        printf("opcode-census: refused at=0x%08X class=%s\n",
               (unsigned)rows[i].first, rows[i].name);
        reported++;
    }
    if (class_count > reported) {
        printf("opcode-census: refused more-classes=%u\n",
               (unsigned)(class_count - reported));
    }
    swi_print(max_report);

    free(image);
    if ((uint64_t)supported + refused + bus != words) {
        printf("opcode-census: invariant=broken\n");
        return 1;
    }
    return 0;
}

/* A four-word synthetic image: one supported instruction, one cond-0xF word
 * (refused `undefined`), one SWI, and one data-like word that is not code. No
 * game bytes are involved. */
static int fixture(void) {
    static const uint32_t words[4] = {
        0xE1A00000u, /* mov r0, r0 */
        0xF0000000u, /* cond 1111: undefined */
        0xEF000012u, /* swi 0x12 */
        0x02000000u, /* a literal-pool value, not an instruction */
    };
    uint8_t image[sizeof words];
    for (unsigned i = 0; i < 4u; i++) {
        image[i * 4u] = (uint8_t)(words[i] & 0xFFu);
        image[i * 4u + 1u] = (uint8_t)((words[i] >> 8) & 0xFFu);
        image[i * 4u + 2u] = (uint8_t)((words[i] >> 16) & 0xFFu);
        image[i * 4u + 3u] = (uint8_t)((words[i] >> 24) & 0xFFu);
    }
    memcpy(g_ram, image, sizeof image);

    class_row rows[MAX_CLASSES];
    unsigned class_count = 0u;
    swi_reset();
    uint32_t supported = 0u;
    uint32_t refused = 0u;
    uint32_t bus = 0u;

    printf("opcode-census: swept source=synthetic image=synthetic "
           "load=0x%08X\n", (unsigned)DEFAULT_LOAD);
    for (unsigned i = 0; i < 4u; i++) {
        const uint32_t address = DEFAULT_LOAD + i * 4u;
        uint32_t number = 0u;
        if (swi_number(words[i], &number)) {
            swi_note(number, address);
        }
        const char *detail = NULL;
        const dq_interp_result result =
            census_word(address, words[i], &detail);
        if (result == DQ_INTERP_OK || result == DQ_INTERP_STOP) {
            supported++;
        } else if (result == DQ_INTERP_FAULT_BUS) {
            bus++;
        } else {
            refused++;
            const char *name = detail != NULL ? detail : "unknown";
            const unsigned slot = class_slot(rows, &class_count, name);
            rows[slot].count++;
        }
    }
    printf("opcode-census: image=synthetic words=4 supported=%u refused=%u "
           "bus=%u swi=%u\n",
           (unsigned)supported, (unsigned)refused, (unsigned)bus,
           (unsigned)g_swi_sites);
    for (unsigned i = 0; i < class_count; i++) {
        printf("opcode-census: refused class=%s count=%u\n",
               rows[i].name, (unsigned)rows[i].count);
    }
    swi_print(DEFAULT_MAX_REPORT);
    return 0;
}

int main(int argc, char **argv) {
    image_spec specs[MAX_IMAGES];
    unsigned spec_count = 0u;
    bool use_fixture = false;
    const char *code_list_path = NULL;
    unsigned max_report = DEFAULT_MAX_REPORT;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--fixture") == 0) {
            use_fixture = true;
        } else if (strcmp(argv[i], "--max-report") == 0 && i + 1 < argc) {
            const long value = strtol(argv[++i], NULL, 0);
            if (value <= 0 || value > 4096) {
                printf("opcode-census: refused=max-report\n");
                return 2;
            }
            max_report = (unsigned)value;
        } else if (strcmp(argv[i], "--code-list") == 0 && i + 1 < argc) {
            code_list_path = argv[++i];
        } else if (strcmp(argv[i], "--arm9") == 0 && i + 1 < argc) {
            if (spec_count >= MAX_IMAGES) {
                printf("opcode-census: refused=too-many-images\n");
                return 2;
            }
            specs[spec_count].path = argv[++i];
            specs[spec_count].load = DEFAULT_LOAD;
            spec_count++;
        } else if (strcmp(argv[i], "--overlay") == 0 && i + 1 < argc) {
            if (spec_count >= MAX_IMAGES) {
                printf("opcode-census: refused=too-many-images\n");
                return 2;
            }
            specs[spec_count].path = argv[++i];
            if (i + 2 < argc && strcmp(argv[i + 1], "--load") == 0) {
                specs[spec_count].load =
                    (uint32_t)strtoul(argv[i + 2], NULL, 0);
                i += 2;
            } else {
                printf("opcode-census: refused=overlay-needs-load path=%s\n",
                       specs[spec_count].path);
                return 2;
            }
            spec_count++;
        } else {
            printf("usage: opcode_census --fixture | --arm9 PATH "
                   "[--code-list FILE] [--max-report N]\n"
                   "       opcode_census --arm9 PATH --overlay PATH "
                   "--load ADDR [...]\n");
            return 2;
        }
    }

    if (use_fixture && spec_count > 0u) {
        printf("opcode-census: refused=fixture-with-image\n");
        return 2;
    }
    if (!use_fixture && spec_count == 0u) {
        printf("opcode-census: refused=no-image\n");
        return 2;
    }

    g_ram = calloc(1u, RAM_BYTES);
    if (g_ram == NULL) {
        printf("opcode-census: refused=ram-memory\n");
        return 2;
    }
    if (!dq_bus_init(&g_bus, g_ram, RAM_BYTES, RAM_BASE)) {
        printf("opcode-census: refused=bus-init\n");
        free(g_ram);
        return 2;
    }

    uint32_t *code_list = NULL;
    size_t code_count = 0u;
    if (code_list_path != NULL) {
        uint8_t *text = NULL;
        size_t text_size = 0;
        if (!read_file(code_list_path, &text, &text_size)) {
            free(g_ram);
            return 2;
        }
        code_list = calloc(text_size / 2u + 1u, sizeof *code_list);
        if (code_list == NULL) {
            free(text);
            free(g_ram);
            printf("opcode-census: refused=code-list-memory\n");
            return 2;
        }
        size_t start = 0u;
        for (size_t i = 0; i <= text_size; i++) {
            if (i == text_size || text[i] == '\n' || text[i] == '\r') {
                if (i > start) {
                    char line[32];
                    size_t length = i - start;
                    if (length >= sizeof line) {
                        length = sizeof line - 1u;
                    }
                    memcpy(line, text + start, length);
                    line[length] = '\0';
                    char *end = NULL;
                    const unsigned long value = strtoul(line, &end, 0);
                    if (end != line) {
                        code_list[code_count++] = (uint32_t)value;
                    }
                }
                start = i + 1u;
            }
        }
        free(text);
        if (code_count == 0u) {
            free(code_list);
            free(g_ram);
            printf("opcode-census: refused=code-list-empty\n");
            return 2;
        }
    }

    int status = 0;
    if (use_fixture) {
        status = fixture();
    } else {
        for (unsigned i = 0; i < spec_count && status == 0; i++) {
            status = sweep(&specs[i], code_list, code_count, max_report);
        }
    }
    if (status == 0) {
        if (code_list != NULL) {
            printf("opcode-census: limit=restricted-to-%u-listed-addresses "
                   "so-an-address-is-code-only-if-that-list-is "
                   "bus-is-a-sandbox-artifact\n",
                   (unsigned)code_count);
        } else {
            printf("opcode-census: limit=linear-sweep-includes-data "
                   "so-a-refused-address-may-be-a-literal-pool-table-or-"
                   "string-not-code flags-set-so-the-condition-passes "
                   "bus-is-a-sandbox-artifact-128MiB-window-not-the-DS-map\n");
        }
        printf("opcode-census: result=PASS\n");
    } else {
        printf("opcode-census: result=FAIL\n");
    }
    free(code_list);
    free(g_ram);
    return status;
}
