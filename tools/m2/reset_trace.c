/* Host executed-address trace: which instructions the reset prefix runs (M2-138).
 *
 * Why this exists: the console's stop is measured (CTR-122: six executed
 * instructions, then `mrc p15,0,r0,c1,c0,0` at 0x02000AB0) and the host walk
 * (CTR-126) gives a count and the next refusal, but not *which* addresses ran.
 * This tool prints one line per executed instruction, so the hardware report's
 * six-instruction PC sequence can be compared directly. It is not hardware or
 * gameplay evidence.
 *
 *   build/host/reset_trace --arm9 PATH    the local USA image (pinned SHA-1)
 *   build/host/reset_trace --fixture      a built-in synthetic program
 *   ... plus --max-steps N: the caller's bound (M2-154). The default is the
 *       compiled constant, and a budget end fails by name.
 *
 * The memory-init loop after the DTCM configuration write is finite
 * (CTR-133): the prefix zeroes about 16 KiB and then refuses at
 * `load-store-post-index` at 0x02000A34 after 18,546 executed instructions.
 * The bound is a caller limit: a trace that hits it fails by name and never
 * prints a refusal that did not happen.
 *
 *   ... plus --dump-writes: print the guest's own writes in address order
 *       as aligned 4-byte words with the changed-byte mask and a digest of
 *       the bytes shown, so the write report can be re-audited without the
 *       temporary diagnostic that had to be reverted (M2-160). The cap is
 *       named (`--dump-cap N`, default 256, at most 4096): a dump past it
 *       is a named truncation, never a silent one, and an invalid cap is a
 *       usage error. Nothing is printed without the flag, so a plain trace
 *       is byte-identical.
 *
 *   ... plus --itcm PATH: place the verified ITCM slice at 0x01FF8000, the
 *       same contract `reset_walk --itcm` uses. Without it the prefix stops on
 *       a fetch inside the bank's zeroed BSS at 0x01FFD364, which is a real
 *       end but not the one the boundary needs.
 *
 *   ... plus --resume-ipc: trace the post-IPC **sub-boundary** (CTR-160). The
 *       entry is run silently to the refused 2-byte write to IPCFIFOCNT at
 *       0x020CAD78; the state that run reached is kept (nothing is reset, so
 *       registers, flags and memory are its own) and the continuation from
 *       0x020CAD7C is traced address by address. The premise is checked: a run
 *       that does not first reach exactly that store refuses with the end it
 *       did reach. Every boundary line carries
 *       `handshake=not-crossed ipc-store=not-performed`, because the peer is
 *       absent and this is *not* the handshake being crossed.
 *
 *       The premise run prints no per-instruction lines: 598,325 of them would
 *       bury the 189 that matter. Its summary names how many distinct PCs the
 *       continuation touched and which `bl` targets it entered, and says
 *       `note=call-targets-not-named-functions` - this tool has no symbol
 *       table, so it names call targets and never invents a function range.
 *
 * The resolver below is *test-configured*: it answers the control register
 * (CRn 1, crm 0, op2 0) with 0x00054078 and CRn 7 with the documented
 * no-op. That value is not a 3DS value - OA-019 owns those - and every other
 * access is refused by name. A *test-configured* CP15 write recorder
 * (M2-141) records the DTCM configuration write and changes nothing, so the
 * trace goes past the 15 instructions CTR-126 measured; the guest RAM window
 * is digested before and after the trace and must be unchanged.
 *
 * The program is stepped with the interpreter's public API, one instruction at
 * a time, from the entry, with a bounded count. A step's class is the top
 * three bits of the instruction word (000/001/010 data-processing, 100/101
 * branch, 011 load-store, as the header states), and a refusal names the
 * interpreter's own class. The tool never steps past the stop or refusal, and
 * it reads only the image file the caller names; it prints no string from it.
 * Nothing is committed: the image is git-ignored and never part of the
 * repository.
 */
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dqix3ds/cp15.h"
#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/game_runtime.h"
#include "dqix3ds/cp15_guest.h"
#include "dqix3ds/itcm_bank.h"
#include "dqix3ds/guest_interp.h"
#include "dqix3ds/memory.h"
#include "dqix3ds/report_digest.h"
#include "dqix3ds/sha1.h"

#define ENTRY_PC 0x02000800u
/* Must cover the reset prefix's 488,159 instructions (CTR-135); a budget end
 * is a strict failure, never a stop. */
#define TRACE_BUDGET 1048576u

/* The post-IPC sub-boundary (CTR-160), the same one `reset_walk --resume-ipc`
 * defines: the refused store is the 2-byte write to IPCFIFOCNT at 0x020CAD78,
 * the instruction after it is 0x020CAD7C, and a run that starts there is a
 * *sub-boundary* - it uses the state the run itself reached, and the one
 * effect it omits is that store. */
#define IPC_STOP_PC 0x020CAD78u
#define IPC_STOP_ADDR 0x04000184u
#define IPC_RESUME_PC 0x020CAD7Cu

/* `--max-steps N` is the caller's own bound (M2-154). The default stays the
 * compiled constant, and a budget end is always the caller's limit: it is
 * named as a failure, never printed as a refusal or a stop that did not
 * happen. Zero, a sign, a fraction or anything but a positive decimal
 * integer is a usage error, never a zero-length trace. */
static uint32_t g_max_steps = TRACE_BUDGET;

#define DUMP_DEFAULT_CAP 256u
#define DUMP_MAX_CAP 4096u

/* `--dump-writes` prints the guest's own writes so the write report can be
 * re-audited without the temporary diagnostic that had to be reverted
 * (M2-160). `--dump-cap N` names the cap; a dump past it is a named
 * truncation. Without the flag nothing is printed at all. */
static bool g_dump_writes;
static uint32_t g_dump_cap = DUMP_DEFAULT_CAP;

static bool parse_steps(const char *text, uint32_t *out) {
    if (text == NULL || *text == '\0') {
        return false;
    }
    for (const char *p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
    }
    errno = 0;
    const unsigned long value = strtoul(text, NULL, 10);
    if (errno != 0 || value == 0ul || value > 0xFFFFFFFFul) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}
#define TEST_CONTROL_VALUE 0x00054078u
#define EXPECTED_IMAGE_SHA1 "c7bd3a50bb95fcd0f4b8469d509718c549ffabc1"
/* The hardware stop executed 6 instructions (CTR-122) and CTR-126's walk with
 * only a read resolver reached 15; a trace that refuses at or before the DTCM
 * configuration write has not passed it. */
#define MIN_EXECUTED 16u

/* The guest's own memory is main RAM plus every attached RAM window (the
 * ARM9 ITCM bank at 0x01FF8000; M2-161), exactly as the walk defines it. */
static bool inside_guest_memory(const dq_bus *bus, uint32_t pc) {
    if (bus == NULL) {
        return false;
    }
    if (pc >= bus->ram_base && pc < bus->ram_base + bus->ram_size) {
        return true;
    }
    for (uint32_t i = 0; i < bus->window_count; ++i) {
        const uint32_t base = bus->window[i].base;
        const uint32_t size = bus->window[i].size;
        if (size != 0u && pc >= base && pc < base + size) {
            return true;
        }
    }
    return false;
}

static unsigned g_cp15_reads;
static unsigned g_cp15_writes;
static unsigned g_cp15_refusals;

/* Every CP15 access that *executed*, listed so the owner can see exactly
 * which values OA-019 has to supply (M2-146). A refused access is never
 * listed: it did not execute, and the refusal class names it already. Each
 * value here is the test-configured handler's or resolver's own value, never a
 * 3DS value and never presented as what the console does. Accesses are
 * grouped per register (kind, CRn, CRm, op2) with a count and the first and
 * last value: the reset prefix writes CP15 37,094 times (CTR-135), so a
 * per-access list would be noise; the bound is over registers and a
 * truncation is named. `varied` says whether the values changed. */
#define MAX_CP15_LIST 64u

typedef struct cp15_listed {
    dq_cp15_kind kind;
    unsigned crn;
    unsigned crm;
    unsigned op2;
    unsigned count;
    uint32_t first_value;
    uint32_t last_value;
    bool varied;
} cp15_listed;

static cp15_listed g_cp15_list[MAX_CP15_LIST];
static unsigned g_cp15_list_count;
static unsigned g_cp15_list_dropped;

static void list_cp15(const dq_cp15_access *access, uint32_t value) {
    for (unsigned i = 0; i < g_cp15_list_count; ++i) {
        cp15_listed *entry = &g_cp15_list[i];
        if (entry->kind == access->kind && entry->crn == access->crn &&
            entry->crm == access->crm && entry->op2 == access->op2) {
            entry->count++;
            entry->last_value = value;
            entry->varied = entry->varied || value != entry->first_value;
            return;
        }
    }
    if (g_cp15_list_count < MAX_CP15_LIST) {
        cp15_listed *entry = &g_cp15_list[g_cp15_list_count++];
        entry->kind = access->kind;
        entry->crn = access->crn;
        entry->crm = access->crm;
        entry->op2 = access->op2;
        entry->count = 1u;
        entry->first_value = value;
        entry->last_value = value;
        entry->varied = false;
    } else {
        g_cp15_list_dropped++;
    }
}

static void print_cp15_list(void) {
    for (unsigned i = 0; i < g_cp15_list_count; i++) {
        const cp15_listed *entry = &g_cp15_list[i];
        printf("reset_trace: cp15 %s crn=%u crm=%u op2=%u count=%u "
               "value=0x%08X last=0x%08X varied=%s host-only\n",
               entry->kind == DQ_CP15_READ ? "read" : "write", entry->crn,
               entry->crm, entry->op2, entry->count,
               (unsigned)entry->first_value, (unsigned)entry->last_value,
               entry->varied ? "yes" : "no");
    }
    if (g_cp15_list_dropped != 0u) {
        printf("reset_trace: cp15 list=truncated dropped=%u host-only\n",
               g_cp15_list_dropped);
    }
}

/* The state where the trace stopped: the interpreter's own CPU and bus, so the
 * owner can compare it with the console's. These are host values, never
 * presented as the console's, and a budget end prints no snapshot because the
 * trace did not stop at a refusal it could describe. */
/* What the guest itself wrote during the prefix: the bytes that differ from
 * the copy taken before it. `bus=changed` is reported with this so a reader
 * can tell how much was written and where instead of reading it as a
 * regression. */
typedef struct bus_change {
    unsigned changed;
    uint32_t first;
    uint32_t last;
} bus_change;

/* The guest's memory is main RAM plus every attached RAM window (M2-163), so
 * the copy taken before the trace, the write report and the dump cover all of
 * them; with no window attached the bytes and lines are exactly as before. */
static unsigned bus_region_count(const dq_bus *bus) {
    return 1u + (bus != NULL ? bus->window_count : 0u);
}

static const uint8_t *bus_region_bytes(const dq_bus *bus, unsigned region,
                                       uint32_t *base, uint32_t *size) {
    if (region == 0u) {
        *base = bus->ram_base;
        *size = bus->ram_size;
        return bus->ram;
    }
    const dq_bus_ram_window *window = &bus->window[region - 1u];
    *base = window->base;
    *size = window->size;
    return window->ram;
}

static size_t bus_region_offset(const dq_bus *bus, unsigned region) {
    size_t at = 0u;
    for (unsigned i = 0; i < region; ++i) {
        uint32_t base = 0u;
        uint32_t size = 0u;
        (void)bus_region_bytes(bus, i, &base, &size);
        at += (size_t)size;
    }
    return at;
}

static size_t bus_image_size(const dq_bus *bus) {
    return bus == NULL ? 0u : bus_region_offset(bus, bus_region_count(bus));
}

static uint8_t *copy_bus(const dq_bus *bus) {
    if (bus == NULL || bus->ram == NULL || bus->ram_size == 0u) {
        return NULL;
    }
    const size_t total = bus_image_size(bus);
    uint8_t *copy = malloc(total);
    if (copy == NULL) {
        return NULL;
    }
    for (unsigned region = 0; region < bus_region_count(bus); ++region) {
        uint32_t base = 0u;
        uint32_t size = 0u;
        const uint8_t *bytes = bus_region_bytes(bus, region, &base, &size);
        if (bytes == NULL || size == 0u) {
            continue;
        }
        memcpy(copy + bus_region_offset(bus, region), bytes, (size_t)size);
    }
    return copy;
}

static bool digest_bus(const dq_bus *bus, char out[DQ_SHA256_HEX + 1]) {
    if (bus == NULL) {
        return false;
    }
    if (bus->window_count == 0u) {
        return dq_report_digest_memory(bus->ram, (size_t)bus->ram_size,
                                       out) == DQ_DIGEST_OK;
    }
    uint8_t *image = copy_bus(bus);
    if (image == NULL) {
        return false;
    }
    const bool ok = dq_report_digest_memory(image, bus_image_size(bus), out) ==
                    DQ_DIGEST_OK;
    free(image);
    return ok;
}

static bool parse_cap(const char *text, uint32_t *out) {
    if (!parse_steps(text, out)) {
        return false;
    }
    return *out <= DUMP_MAX_CAP;
}

static bus_change compare_bus(const dq_bus *bus, const uint8_t *before) {
    bus_change change = {0u, 0u, 0u};
    if (bus == NULL || before == NULL) {
        return change;
    }
    for (unsigned region = 0; region < bus_region_count(bus); ++region) {
        uint32_t base = 0u;
        uint32_t size = 0u;
        const uint8_t *bytes = bus_region_bytes(bus, region, &base, &size);
        const size_t at = bus_region_offset(bus, region);
        if (bytes == NULL) {
            continue;
        }
        for (uint32_t i = 0; i < size; ++i) {
            if (before[at + i] == bytes[i]) {
                continue;
            }
            const uint32_t address = base + i;
            if (change.changed == 0u) {
                change.first = address;
                change.last = address;
            } else if (address < change.first) {
                change.first = address;
            } else if (address > change.last) {
                change.last = address;
            }
            change.changed++;
        }
    }
    return change;
}

/* The write report, made auditable: every aligned word with a changed byte
 * is printed with its address, its bytes and a mask of which bytes changed,
 * in address order, up to the named cap, plus a digest of exactly the bytes
 * shown. A dump past the cap names the truncation; it never truncates
 * silently. This is the interpreter's memory effect, not a console
 * measurement. */
static void print_write_dump(const dq_bus *bus, const uint8_t *before,
                             const bus_change *change, const char *tool) {
    if (!g_dump_writes) {
        return;
    }
    if (before == NULL) {
        printf("%s: dump=refused reason=no-before-copy host-only\n", tool);
        return;
    }
    static uint8_t shown[DUMP_MAX_CAP];
    size_t shown_bytes = 0u;
    bool truncated = false;
    for (unsigned region = 0; region < bus_region_count(bus) && !truncated;
         ++region) {
        uint32_t base = 0u;
        uint32_t size = 0u;
        const uint8_t *bytes = bus_region_bytes(bus, region, &base, &size);
        const size_t at = bus_region_offset(bus, region);
        if (bytes == NULL) {
            continue;
        }
        for (uint32_t word = 0u; word < size && !truncated; word += 4u) {
            uint8_t mask = 0u;
            unsigned width = 0u;
            for (unsigned b = 0u; b < 4u && word + b < size; ++b) {
                if (before[at + word + b] != bytes[word + b]) {
                    mask |= (uint8_t)(1u << b);
                }
                width++;
            }
            if (mask == 0u) {
                continue;
            }
            unsigned bits = 0u;
            for (unsigned b = 0u; b < width; ++b) {
                if (((mask >> b) & 1u) != 0u) {
                    bits++;
                }
            }
            if (shown_bytes + bits > (size_t)g_dump_cap) {
                truncated = true;
                break;
            }
            if (region == 0u) {
                printf("%s: dump word=0x%08X after=%02X%02X%02X%02X "
                       "mask=0x%X host-only\n",
                       tool, (unsigned)(base + word), bytes[word],
                       width > 1u ? bytes[word + 1u] : 0u,
                       width > 2u ? bytes[word + 2u] : 0u,
                       width > 3u ? bytes[word + 3u] : 0u, mask);
            } else {
                printf("%s: dump window=0x%08X word=0x%08X "
                       "after=%02X%02X%02X%02X mask=0x%X host-only\n",
                       tool, (unsigned)base, (unsigned)(base + word),
                       bytes[word], width > 1u ? bytes[word + 1u] : 0u,
                       width > 2u ? bytes[word + 2u] : 0u,
                       width > 3u ? bytes[word + 3u] : 0u, mask);
            }
            for (unsigned b = 0u; b < width; ++b) {
                if (((mask >> b) & 1u) != 0u) {
                    shown[shown_bytes++] = bytes[word + b];
                }
            }
        }
    }
    if (shown_bytes == 0u) {
        printf("%s: dump=none changed=%u host-only\n", tool,
               change->changed);
        return;
    }
    char digest[DQ_SHA256_HEX + 1];
    if (dq_report_digest_memory(shown, shown_bytes, digest) != DQ_DIGEST_OK) {
        printf("%s: dump digest=unavailable bytes=%zu host-only\n", tool,
               shown_bytes);
        return;
    }
    printf("%s: dump digest=%s bytes=%zu host-only\n", tool, digest,
           shown_bytes);
    if (truncated) {
        printf("%s: dump=truncated changed=%u shown=%zu cap=%u host-only\n",
               tool, change->changed, shown_bytes, g_dump_cap);
    }
}

static void print_snapshot(const dq_guest_cpu *cpu, const char *bus_sha,
                          const bus_change *change) {
    printf("reset_trace: snapshot r0=0x%08X r1=0x%08X r2=0x%08X "
           "r3=0x%08X r4=0x%08X r5=0x%08X r6=0x%08X r7=0x%08X "
           "host-only\n",
           (unsigned)cpu->r[0], (unsigned)cpu->r[1], (unsigned)cpu->r[2],
           (unsigned)cpu->r[3], (unsigned)cpu->r[4], (unsigned)cpu->r[5],
           (unsigned)cpu->r[6], (unsigned)cpu->r[7]);
    printf("reset_trace: snapshot r8=0x%08X r9=0x%08X r10=0x%08X "
           "r11=0x%08X r12=0x%08X r13=0x%08X r14=0x%08X r15=0x%08X "
           "cpsr=0x%08X host-only\n",
           (unsigned)cpu->r[8], (unsigned)cpu->r[9], (unsigned)cpu->r[10],
           (unsigned)cpu->r[11], (unsigned)cpu->r[12], (unsigned)cpu->r[13],
           (unsigned)cpu->r[14], (unsigned)cpu->r[15], (unsigned)cpu->cpsr);
    printf("reset_trace: snapshot bus=%s host-only\n", bus_sha);
    printf("reset_trace: snapshot bus-write changed=%u first=0x%08X "
           "last=0x%08X host-only\n",
           change->changed, (unsigned)change->first,
           (unsigned)change->last);
}

static dq_cp15_result test_resolver(void *context,
                                    const dq_cp15_access *access,
                                    uint32_t *value, const char **detail) {
    (void)context;
    if (access->kind == DQ_CP15_READ) {
        g_cp15_reads++;
    } else {
        g_cp15_writes++;
    }
    if (access->cp != 15u) {
        g_cp15_refusals++;
        *detail = dq_cp15_refused_name();
        return DQ_CP15_REFUSED;
    }
    /* CRn 7 is the documented no-op (ADR-014): a read yields 0 and a write
     * changes nothing. */
    if (access->crn == 7u) {
        if (access->kind == DQ_CP15_READ) {
            *value = 0u;
        }
        list_cp15(access, *value);
        return DQ_CP15_OK;
    }
    /* Control register only: the test-configured value, labelled as such. */
    if (access->crn == 1u && access->crm == 0u && access->op2 == 0u) {
        if (access->kind == DQ_CP15_READ) {
            *value = TEST_CONTROL_VALUE;
        }
        list_cp15(access, *value);
        return DQ_CP15_OK;
    }
    g_cp15_refusals++;
    *detail = "cp15-config";
    return DQ_CP15_REFUSED;
}

static const dq_cp15_resolver k_resolver = {"test-configured", test_resolver,
                                           NULL};

static unsigned g_recorded_writes;
static uint32_t g_last_written;

/* The test-configured writer: it records the write and changes nothing. */
static dq_cp15_result test_recorder(void *context,
                                    const dq_cp15_access *access,
                                    uint32_t value, const char **detail) {
    (void)context;
    if (access->cp != 15u) {
        *detail = dq_cp15_refused_name();
        return DQ_CP15_REFUSED;
    }
    g_recorded_writes++;
    g_last_written = value;
    list_cp15(access, value);
    return DQ_CP15_OK;
}

static const dq_cp15_writer k_writer = {"test-recorder", test_recorder, NULL};

/* The executed instruction's class, from bits 27-26 as the interpreter's
 * header states them (000 data-processing, 01 load/store, 10 branch, 11
 * coprocessor). Bits 27-25 are *not* the class: bit 25 is the load/store
 * immediate flag, so switching on it labelled post-indexed loads
 * data-processing (CTR-135's decoder bug). A refusal never uses this
 * mapping: it prints the interpreter's own class name instead, so
 * `swap`/`coprocessor` here are only the names those refused encodings
 * would get. */
static const char *word_class(uint32_t word) {
    switch ((word >> 26) & 3u) {
    case 0u:
        if (((word >> 24) & 0xFu) == 0x0u && ((word >> 4) & 0xFu) == 9u) {
            return "multiply";
        }
        return "data-processing";
    case 1u:
        return "load-store";
    case 2u:
        return "branch";
    default:
        if (((word >> 23) & 0x1Fu) == 0x2u && ((word >> 20) & 3u) == 0u) {
            return "swap";
        }
        return "coprocessor";
    }
}

/* A coprocessor register transfer to CP15 executed through the registered
 * resolver (CTR-123), so it is named for the CP15 transfer it is, not
 * `coprocessor` (that would be a refused class). */
static bool cp15_word(uint32_t word) {
    return ((word >> 24) & 0xFu) == 0xEu && ((word >> 4) & 1u) == 1u &&
           ((word >> 8) & 0xFu) == 15u;
}

static void hex(const uint8_t digest[20], char out[41]) {
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < 20u; i++) {
        out[i * 2u] = digits[digest[i] >> 4];
        out[i * 2u + 1u] = digits[digest[i] & 0x0Fu];
    }
    out[40] = '\0';
}

/* The fixture is a synthetic program, never game bytes: three instructions at
 * the entry, `mov r0,#1; add r0,r0,#1; bx lr`. `lr` is 0, so the next fetch
 * is at 0, which this bus does not map: a named bus refusal, not a fabricated
 * stop. */
static void build_fixture(uint8_t *image, size_t size) {
    static const uint32_t words[] = {0xE3A00001u, 0xE2800001u, 0xE12FFF1Eu};
    memset(image, 0, size);
    for (unsigned i = 0; i < (unsigned)(sizeof words / sizeof words[0]); i++) {
        const size_t at =
            (size_t)(ENTRY_PC - DQ_GAME_RAM_BASE) + (size_t)i * 4u;
        image[at] = (uint8_t)(words[i] & 0xFFu);
        image[at + 1u] = (uint8_t)((words[i] >> 8) & 0xFFu);
        image[at + 2u] = (uint8_t)((words[i] >> 16) & 0xFFu);
        image[at + 3u] = (uint8_t)((words[i] >> 24) & 0xFFu);
    }
}

static int prepare(void) {
    if (!dq_game_runtime_init()) {
        fprintf(stderr, "error: game runtime init failed\n");
        return 0;
    }
    /* The runtime installs the guest ARM946E-S model at init; this tool
     * injects its own test resolver for the trace, so take the registry back. */
    dq_guest_cp15_uninstall();
    if (!dq_cp15_register(&k_resolver)) {
        fprintf(stderr, "error: could not register the test resolver\n");
        return 0;
    }
    if (!dq_cp15_register_writer(&k_writer)) {
        fprintf(stderr, "error: could not register the test recorder\n");
        return 0;
    }
    return 1;
}

/* The interpreter runs on the runtime's own CPU and bus, so the trace is the
 * same state a run would see. `stop_pc` is an address this runtime cannot
 * map, so a refusal (never a stop) ends the trace. */
static int trace(bool fixture, const char *sha) {
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    dq_bus *bus = dq_game_runtime_bus();
    dq_interp interp;
    if (!cpu || !bus || !dq_interp_init(&interp, cpu, bus)) {
        fprintf(stderr, "error: could not bind the interpreter\n");
        return 1;
    }
    interp.stop_pc = 0xFFFFFFFFu;
    cpu->r[15] = ENTRY_PC;
    cpu->cpsr &= ~DQ_CPSR_T_BIT;

    /* The recorder's "changes nothing" claim is measured: the guest RAM
     * window is digested before and after the trace. */
    char bus_before[DQ_SHA256_HEX + 1];
    char bus_after[DQ_SHA256_HEX + 1];
    if (!digest_bus(bus, bus_before)) {
        fprintf(stderr, "error: could not digest the bus before the trace\n");
        return 1;
    }
    uint8_t *bus_copy = copy_bus(bus);
    if (bus_copy == NULL) {
        fprintf(stderr, "error: could not copy the bus before the trace\n");
        return 1;
    }
    uint32_t count = 0u;
    uint32_t last_pc = ENTRY_PC;
    bool refused = false;
    const char *refusal = NULL;

    for (uint32_t i = 0; i < g_max_steps; ++i) {
        const uint32_t pc = cpu->r[15];
        uint32_t word = 0u;
        last_pc = pc;
        if (!dq_bus_read32(bus, pc, &word)) {
            printf("reset_trace: pc=0x%08X word=(unreadable) class=fetch-bus "
                   "count=%u\n",
                   (unsigned)pc, (unsigned)count);
            refused = true;
            refusal = "fetch-bus";
            break;
        }
        const dq_interp_result result = dq_interp_step(&interp);
        if (result == DQ_INTERP_OK) {
            printf("reset_trace: pc=0x%08X word=0x%08X class=%s\n",
                   (unsigned)pc, (unsigned)word,
                   cp15_word(word) ? "cp15-transfer" : word_class(word));
            count++;
            continue;
        }
        /* A refusal names the interpreter's own class at its own PC; the
         * trace stops there and never runs past it. */
        last_pc = interp.fault_pc;
        refusal = result == DQ_INTERP_FAULT_BUS
                      ? "bus"
                      : (interp.detail != NULL ? interp.detail
                                               : dq_interp_result_name(result));
        printf("reset_trace: pc=0x%08X word=0x%08X class=%s refused\n",
               (unsigned)interp.fault_pc, (unsigned)word, refusal);
        refused = true;
        break;
    }

    if (!digest_bus(bus, bus_after)) {
        fprintf(stderr, "error: could not digest the bus after the trace\n");
        return 1;
    }
    const bool bus_equal = strcmp(bus_before, bus_after) == 0;
    const bus_change change = compare_bus(bus, bus_copy);
    print_write_dump(bus, bus_copy, &change, "reset_trace");
    free(bus_copy);

    print_cp15_list();
    printf("reset_trace: count=%u last_pc=0x%08X refusal=%s cp15_reads=%u "
           "cp15_writes=%u cp15_refusals=%u recorded=%u last_write=0x%08X "
           "bus=%s resolver=test-configured image=%s host-only\n",
           (unsigned)count, (unsigned)last_pc, refusal != NULL ? refusal : "none",
           g_cp15_reads, g_cp15_writes, g_cp15_refusals, g_recorded_writes,
           (unsigned)g_last_written, bus_equal ? "equal" : "changed", sha);

    /* A budget end is the caller's limit, not an observed stop, so it prints
     * no snapshot of a stop that did not happen. */
    const bool hit_budget = !refused && count == g_max_steps;
    if (!hit_budget) {
        print_snapshot(cpu, bus_after, &change);
    }

    if (fixture) {
        /* Exactly the three fixture instructions, then the bus refusal at 0. */
        const bool pass = count == 3u && refused &&
                          strcmp(refusal, "fetch-bus") == 0 &&
                          last_pc == 0u && bus_equal;
        if (!pass) {
            printf("reset_trace: fixture result=UNEXPECTED count=%u "
                   "reason=%s\n",
                   (unsigned)count,
                   hit_budget ? "budget-before-a-refusal" : "differs");
            return 1;
        }
        printf("reset_trace: fixture result=PASS\n");
        return 0;
    }

    const bool inside = inside_guest_memory(bus, last_pc);
    /* Past the DTCM configuration write the prefix runs a finite
     * memory-init loop and then refuses by name (CTR-133); a budget end is a
     * named failure, never a refusal that did not happen. */
    const bool budget = !refused && count == g_max_steps;
    /* Past the memory-init loops the prefix writes guest memory itself, so
     * the bus digest is reported, not required to be unchanged; "the
     * handler records only" is proven by the CP15 test (byte-identical
     * after a handled write). */
    const bool pass = count >= MIN_EXECUTED && refused && inside &&
                      g_recorded_writes >= 1u;
    if (!pass) {
        printf("reset_trace: result=UNEXPECTED count=%u last_pc=0x%08X "
               "reason=%s\n",
               (unsigned)count, (unsigned)last_pc,
                              count < MIN_EXECUTED ? "no-progress-past-the-dtcm-write"
                    : budget ? "budget-before-a-refusal"
                            : !refused ? "no-refusal"
                          : !inside ? "last-pc-outside-the-window"
                                    : g_recorded_writes < 1u
                                          ? "no-recorded-write"
                                          : "unnamed-end");
        return 1;
    }
    printf("reset_trace: result=PASS\n");
    return 0;
}

/* The ITCM bank is not part of the ARM9 body: the loader copies 5,952 bytes
 * to 0x01FF8000, and without it the prefix stops on a fetch inside that
 * zeroed BSS at 0x01FFD364. `--itcm PATH` places the verified slice, the same
 * contract `reset_walk --itcm` uses; nothing is placed without the flag, so a
 * plain trace is byte-identical. */
static const char *g_itcm_path;

static int place_itcm_bank(void) {
    if (g_itcm_path == NULL) {
        return 0;
    }
    static uint8_t bank[DQ_ITCM_BANK_CODE_SIZE];
    FILE *file = fopen(g_itcm_path, "rb");
    if (!file) {
        printf("reset_trace: refused=itcm-open path=%s\n", g_itcm_path);
        return 2;
    }
    const size_t size = fread(bank, 1, sizeof bank, file);
    const int failed = ferror(file);
    const int extra = fgetc(file);
    fclose(file);
    if (failed || extra != EOF || size != DQ_ITCM_BANK_CODE_SIZE) {
        printf("reset_trace: refused=itcm-size path=%s bytes=%zu expected=%u\n",
               g_itcm_path, size, (unsigned)DQ_ITCM_BANK_CODE_SIZE);
        return 2;
    }
    const dq_itcm_bank_status status = dq_itcm_bank_place_verified(
        dq_game_runtime_bus(), bank, size);
    if (status != DQ_ITCM_BANK_OK) {
        printf("reset_trace: refused=itcm-%s path=%s\n",
               dq_itcm_bank_status_name(status), g_itcm_path);
        return 2;
    }
    printf("reset_trace: itcm placed=0x01FF8000 bytes=%zu sha1=%s host-only\n",
           size, DQ_ITCM_BANK_SHA1);
    return 0;
}

/* Loads the caller's file, verifies the pinned identity, copies it into guest
 * RAM and places the ITCM bank when one was named. Returns 0 on success or the
 * tool's refusal status; `sha` receives the identity actually loaded. */
static int load_pinned_image(const char *path, char sha[41]) {
    static uint8_t image[DQ_GAME_RAM_SIZE];
    FILE *file = fopen(path, "rb");
    if (!file) {
        printf("reset_trace: refused=image-open path=%s\n", path);
        return 2;
    }
    const size_t size = fread(image, 1, sizeof image, file);
    const int failed = ferror(file);
    const int extra = fgetc(file);
    fclose(file);
    if (failed || extra != EOF) {
        printf("reset_trace: refused=image-size path=%s bytes=%zu\n", path,
               size);
        return 2;
    }
    if (size == 0u) {
        printf("reset_trace: refused=image-size path=%s bytes=0\n", path);
        return 2;
    }

    uint8_t digest[20];
    dq_sha1(image, size, digest);
    hex(digest, sha);
    if (strcmp(sha, EXPECTED_IMAGE_SHA1) != 0) {
        printf("reset_trace: refused=image-identity image=%s expected=%s\n", sha,
               EXPECTED_IMAGE_SHA1);
        return 2;
    }
    if (!dq_game_runtime_load_image(image, size)) {
        printf("reset_trace: refused=image-load bytes=%zu\n", size);
        return 2;
    }
    return place_itcm_bank();
}

/* --- the post-IPC sub-boundary (CTR-160) -------------------------------- */

/* Distinct addresses, so the summary can say how much of the continuation is
 * different code rather than 189 lines of one loop. Bounded, and a bound that
 * is hit is named, never silently dropped. */
#define MAX_DISTINCT_PCS 4096u
#define MAX_CALL_TARGETS 64u

static uint32_t g_seen_pc[MAX_DISTINCT_PCS];
static unsigned g_seen_pc_count;
static bool g_seen_pc_truncated;
static uint32_t g_call_target[MAX_CALL_TARGETS];
static unsigned g_call_target_count;

static void note_pc(uint32_t pc) {
    for (unsigned i = 0; i < g_seen_pc_count; ++i) {
        if (g_seen_pc[i] == pc) {
            return;
        }
    }
    if (g_seen_pc_count >= MAX_DISTINCT_PCS) {
        g_seen_pc_truncated = true;
        return;
    }
    g_seen_pc[g_seen_pc_count++] = pc;
}

/* A `bl` (cond != 0xF, bits 27-25 = 101) enters a function, so its target is
 * the only function boundary this tool can name without a closure manifest.
 * It is reported as a *call target*, never as a decomp function: the tool has
 * no symbol table and will not invent one. */
static bool bl_target(uint32_t pc, uint32_t word, uint32_t *target) {
    if (((word >> 25) & 7u) != 5u) {
        return false;
    }
    if ((word >> 28) == 0xFu) {
        return false;
    }
    uint32_t offset = (word & 0x00FFFFFFu) << 2;
    if ((offset & 0x02000000u) != 0u) {
        offset |= 0xFC000000u; /* sign-extend bit 25 */
    }
    *target = pc + 8u + offset;
    return true;
}

static void note_call_target(uint32_t target) {
    for (unsigned i = 0; i < g_call_target_count; ++i) {
        if (g_call_target[i] == target) {
            return;
        }
    }
    if (g_call_target_count < MAX_CALL_TARGETS) {
        g_call_target[g_call_target_count++] = target;
    }
}

/* `--resume-ipc`: trace the continuation after the refused IPC FIFO store.
 *
 * The premise run is silent - printing 598,325 addresses would bury the 189
 * that matter - and it is checked, not assumed: the entry must first end on a
 * 2-byte write to 0x04000184 at 0x020CAD78, or the boundary refuses and names
 * what it reached instead. Nothing is reset between the runs, so registers,
 * flags and memory are the run's own; the one omitted effect is that store.
 *
 * This is not the handshake being crossed and no line says it was: the peer is
 * absent, so what is traced is the code *after* the store. */
static int run_boundary_ipc(const char *path) {
    if (!prepare()) {
        return 1;
    }
    char sha[41];
    const int loaded = load_pinned_image(path, sha);
    if (loaded != 0) {
        return loaded;
    }
    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    dq_bus *bus = dq_game_runtime_bus();
    dq_interp interp;
    if (!cpu || !bus || !dq_interp_init(&interp, cpu, bus)) {
        fprintf(stderr, "error: could not bind the interpreter\n");
        return 1;
    }
    interp.stop_pc = 0xFFFFFFFFu;
    cpu->r[15] = ENTRY_PC;
    cpu->cpsr &= ~DQ_CPSR_T_BIT;

    const clock_t premise_began = clock();
    uint32_t premise_count = 0u;
    dq_interp_result premise_result = DQ_INTERP_OK;
    for (uint32_t i = 0; i < g_max_steps; ++i) {
        premise_result = dq_interp_step(&interp);
        if (premise_result != DQ_INTERP_OK) {
            break;
        }
        premise_count++;
    }
    const double premise_ms =
        1000.0 * (double)(clock() - premise_began) / (double)CLOCKS_PER_SEC;

    const bool premise =
        premise_result == DQ_INTERP_FAULT_BUS &&
        interp.fault_pc == IPC_STOP_PC && interp.fault_addr == IPC_STOP_ADDR &&
        interp.fault_width == 2u && interp.fault_write;
    if (!premise) {
        const char *next =
            premise_result == DQ_INTERP_OK
                ? "budget"
                : (premise_result == DQ_INTERP_FAULT_BUS
                       ? "bus"
                       : (interp.detail != NULL
                              ? interp.detail
                              : dq_interp_result_name(premise_result)));
        printf("reset_trace: boundary=post-ipc refused=premise reached=%u "
               "next=%s fault_pc=0x%08X addr=0x%08X width=%u write=%u "
               "expected_pc=0x%08X expected_addr=0x%08X host-only\n",
               (unsigned)premise_count, next, (unsigned)interp.fault_pc,
               (unsigned)interp.fault_addr, (unsigned)interp.fault_width,
               interp.fault_write ? 1u : 0u, (unsigned)IPC_STOP_PC,
               (unsigned)IPC_STOP_ADDR);
        return 1;
    }
    printf("reset_trace: boundary=post-ipc premise=0x%08X resume=0x%08X "
           "reached=%u handshake=not-crossed ipc-store=not-performed "
           "host-only\n",
           (unsigned)IPC_STOP_PC, (unsigned)IPC_RESUME_PC,
           (unsigned)premise_count);

    /* The second run. A fresh interpreter is bound to the *same* CPU and bus,
     * so r0-r14, cpsr and every written byte carry over; only the PC moves. */
    dq_interp second;
    if (!dq_interp_init(&second, cpu, bus)) {
        fprintf(stderr, "error: could not bind the interpreter again\n");
        return 1;
    }
    second.stop_pc = 0xFFFFFFFFu;
    cpu->r[15] = IPC_RESUME_PC;
    cpu->cpsr &= ~DQ_CPSR_T_BIT;

    const clock_t second_began = clock();
    uint32_t count = 0u;
    uint32_t last_pc = IPC_RESUME_PC;
    bool refused = false;
    const char *refusal = NULL;
    dq_interp_result result = DQ_INTERP_OK;
    for (uint32_t i = 0; i < g_max_steps; ++i) {
        const uint32_t pc = cpu->r[15];
        uint32_t word = 0u;
        last_pc = pc;
        if (!dq_bus_read32(bus, pc, &word)) {
            printf("reset_trace: pc=0x%08X word=(unreadable) class=fetch-bus "
                   "count=%u\n",
                   (unsigned)pc, (unsigned)count);
            refused = true;
            refusal = "fetch-bus";
            result = DQ_INTERP_FAULT_BUS;
            break;
        }
        result = dq_interp_step(&second);
        if (result == DQ_INTERP_OK) {
            printf("reset_trace: pc=0x%08X word=0x%08X class=%s\n",
                   (unsigned)pc, (unsigned)word,
                   cp15_word(word) ? "cp15-transfer" : word_class(word));
            count++;
            note_pc(pc);
            uint32_t target = 0u;
            if (bl_target(pc, word, &target)) {
                note_call_target(target);
            }
            continue;
        }
        last_pc = second.fault_pc;
        refusal = result == DQ_INTERP_FAULT_BUS
                      ? "bus"
                      : (second.detail != NULL
                             ? second.detail
                             : dq_interp_result_name(result));
        printf("reset_trace: pc=0x%08X word=0x%08X class=%s refused\n",
               (unsigned)second.fault_pc, (unsigned)word, refusal);
        refused = true;
        break;
    }
    const double second_ms =
        1000.0 * (double)(clock() - second_began) / (double)CLOCKS_PER_SEC;

    const uint32_t addr = (uint32_t)second.fault_addr;
    const char *device = NULL;
    if (refused && result == DQ_INTERP_FAULT_BUS) {
        device = dq_ds_io_refused_name(addr);
        if (device == NULL) {
            device = dq_ds_io_register_name(addr);
        }
        if (device == NULL) {
            device = "unmodeled";
        }
    }
    printf("reset_trace: boundary executed=%u next=%s fault_pc=0x%08X "
           "addr=0x%08X width=%u write=%u device=%s distinct_pcs=%u",
           (unsigned)count, refused ? (refusal != NULL ? refusal : "bus")
                                    : "budget",
           (unsigned)last_pc, (unsigned)addr, (unsigned)second.fault_width,
           second.fault_write ? 1u : 0u, device != NULL ? device : "none",
           (unsigned)g_seen_pc_count);
    /* Call targets are the only function boundaries this tool can name without
     * a closure manifest; they are labelled as such, never as functions. */
    printf(" calls=%u targets=", (unsigned)g_call_target_count);
    if (g_call_target_count == 0u) {
        printf("none");
    }
    for (unsigned i = 0; i < g_call_target_count; ++i) {
        printf("%s0x%08X", i == 0u ? "" : ",", (unsigned)g_call_target[i]);
    }
    printf(" note=call-targets-not-named-functions%s handshake=not-crossed "
           "host-only\n",
           g_seen_pc_truncated ? " distinct=truncated" : "");

    const bool budget = !refused && count == g_max_steps;
    const bool named_bus = refused && result == DQ_INTERP_FAULT_BUS &&
                           device != NULL;
    if (budget || count == 0u || !named_bus) {
        printf("reset_trace: boundary result=UNEXPECTED executed=%u "
               "reason=%s\n",
               (unsigned)count,
               budget ? "budget-before-a-device"
                      : count == 0u ? "no-instruction-executed"
                                    : "end-not-a-named-device");
        return 1;
    }
    printf("reset_trace: boundary result=PASS end=ipc device=%s "
           "addr=0x%08X handshake=not-crossed host-only\n",
           device, (unsigned)addr);
    fprintf(stderr,
            "reset_trace: timing boundary_premise_ms=%.2f boundary_ms=%.2f "
            "host-only\n",
            premise_ms, second_ms);
    return 0;
}

static int run_image(const char *path) {
    if (!prepare()) {
        return 1;
    }
    char sha[41];
    const int loaded = load_pinned_image(path, sha);
    if (loaded != 0) {
        return loaded;
    }
    return trace(false, sha);
}

static int run_fixture(void) {
    static uint8_t image[0x1000u];
    if (!prepare()) {
        return 1;
    }
    build_fixture(image, sizeof image);
    if (!dq_game_runtime_load_image(image, sizeof image)) {
        printf("reset_trace: refused=fixture-load\n");
        return 2;
    }
    return trace(true, "fixture");
}

int main(int argc, char **argv) {
    const char *arm9 = NULL;
    bool fixture = false;
    bool resume_ipc = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--arm9") == 0 && i + 1 < argc) {
            arm9 = argv[++i];
        } else if (strcmp(argv[i], "--itcm") == 0 && i + 1 < argc) {
            g_itcm_path = argv[++i];
        } else if (strcmp(argv[i], "--fixture") == 0) {
            fixture = true;
        } else if (strcmp(argv[i], "--resume-ipc") == 0) {
            resume_ipc = true;
        } else if (strcmp(argv[i], "--max-steps") == 0 && i + 1 < argc) {
            if (!parse_steps(argv[++i], &g_max_steps)) {
                fprintf(stderr, "usage: --max-steps needs a positive "
                                "decimal integer\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--dump-writes") == 0) {
            g_dump_writes = true;
        } else if (strcmp(argv[i], "--dump-cap") == 0 && i + 1 < argc) {
            if (!parse_cap(argv[++i], &g_dump_cap)) {
                fprintf(stderr, "usage: --dump-cap needs a positive "
                                "decimal integer of at most %u\n",
                        (unsigned)DUMP_MAX_CAP);
                return 2;
            }
        } else {
            fprintf(stderr,
                    "usage: reset_trace --arm9 PATH [--itcm PATH] "
                    "[--resume-ipc] | --fixture "
                    "[--max-steps N] "
                    "[--dump-writes [--dump-cap N]]\n");
            return 2;
        }
    }
    if ((arm9 == NULL) == !fixture) {
        fprintf(stderr, "usage: reset_trace --arm9 PATH [--itcm PATH] "
                        "[--resume-ipc] | --fixture "
                        "[--max-steps N] "
                        "[--dump-writes [--dump-cap N]]\n");
        return 2;
    }
    if (resume_ipc && arm9 == NULL) {
        fprintf(stderr, "usage: --resume-ipc needs --arm9 PATH\n");
        return 2;
    }
    if (arm9 != NULL) {
        return resume_ipc ? run_boundary_ipc(arm9) : run_image(arm9);
    }
    return run_fixture();
}
