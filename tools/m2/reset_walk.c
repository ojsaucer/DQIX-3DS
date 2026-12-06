/* Host reset walk: how far the real crt0 executes off-device (M2-135).
 *
 * Why this exists: the console's stop is measured (CTR-122: 6 executed
 * instructions, then `mrc p15,0,r0,c1,c0,0` at 0x02000AB0) and the CP15 access
 * is a registered input (CTR-123), but nothing runs the reset prefix on the
 * host to say which instruction refuses next. This tool does exactly that, and
 * it is not hardware or gameplay evidence.
 *
 *   build/host/reset_walk --arm9 PATH    the local USA image (pinned SHA-1)
 *   build/host/reset_walk --fixture      a built-in synthetic program
 *   ... plus --no-resolver: run exactly as the app does, with no CP15
 *       handler registered (M2-140). That is the *console's* path: the walk
 *       must then reproduce CTR-122's stop exactly - 6 executed
 *       instructions and the `mrc p15,0,r0,c1,c0,0` at 0x02000AB0 refused
 *       as `coprocessor` - and any other count, class or address is a
 *       failure. The app registers no resolver, so this mode is the
 *       off-device double-check of the only hardware stop we have.
 *
 * The resolver mode also registers a *test-configured* CP15 write recorder
 * (M2-141, CTR-129's writer): the DTCM configuration write at 0x02000AD4 is
 * recorded and changes nothing, so the walk goes past the 15 instructions
 * CTR-126 measured. The recorder never touches the bus, the TCM layout or the
 * CPU, and every value it stores is a caller test configuration, never a 3DS
 * value (OA-019 owns those). The tool digests the guest RAM window before and
 * after the prefix, so "the handler records only" is measured: with the
 * handler installed the bus digest must be unchanged, exactly like the
 * no-resolver console path.
 *
 * The memory-init loop after the DTCM configuration write is finite, and the
 * raised bound says so: on the pinned image the prefix zeroes about 16 KiB
 * (`cmp r1,r12` / `stmia r1!,{r0}` between 0x02000958 and 0x02000968) and
 * then refuses at `load-store-post-index` (0x02000A34) after 18,546 executed
 * instructions (CTR-133). The bound below is a caller limit, not a stop: a
 * walk that hits it is a named failure (`fault=budget`), never a refusal that
 * did not happen.
 *
 * The resolver below is *test-configured*: it answers the control register
 * (CRn 1, crm 0, op2 0) with 0x00054078 and CRn 7 with the documented
 * no-op. That value is not a 3DS value - OA-019 owns those - and every other
 * access is refused by name, so the walk ends at the first configuration the
 * 3DS-specific inputs would have to answer. On the pinned image that refusal is
 * `cp15-config` at the DTCM configuration write `mcr p15,0,r0,c6,c0,0`
 * (0x02000AD4), after the control-register read/write and the three
 * cache-maintenance writes the entry's `bl` reaches.
 *
 * This is execution of the interpreter on the host, not on a console. It reads
 * only the image file the caller names and prints no string from it. Nothing is
 * committed: the image is git-ignored and never part of the repository.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "dqix3ds/cp15.h"
#include "dqix3ds/game_runtime.h"
#include "dqix3ds/guest_interp.h"
#include "dqix3ds/memory.h"
#include "dqix3ds/report_digest.h"
#include "dqix3ds/sha1.h"

#define ENTRY_PC 0x02000800u
#define WALK_BUDGET 65536u
#define TEST_CONTROL_VALUE 0x00054078u
#define EXPECTED_IMAGE_SHA1 "c7bd3a50bb95fcd0f4b8469d509718c549ffabc1"
/* The hardware stop executed 6 instructions (CTR-122) and CTR-126's walk with
 * only a read resolver reached 15; a walk that refuses at or before the DTCM
 * configuration write has not passed it. */
#define MIN_EXECUTED 16u
/* Without a registered resolver the app must stop exactly where the console
 * stopped (CTR-122): 6 executed instructions and the control-register read
 * refused at 0x02000AB0. */
#define CONSOLE_EXECUTED 6u
#define CONSOLE_FAULT_PC 0x02000AB0u

static unsigned g_cp15_reads;
static unsigned g_cp15_writes;
static unsigned g_cp15_refusals;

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
        return DQ_CP15_OK;
    }
    /* Control register only: the test-configured value, labelled as such. */
    if (access->crn == 1u && access->crm == 0u && access->op2 == 0u) {
        if (access->kind == DQ_CP15_READ) {
            *value = TEST_CONTROL_VALUE;
        }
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
    return DQ_CP15_OK;
}

static const dq_cp15_writer k_writer = {"test-recorder", test_recorder, NULL};

static const char *fault_name(dq_runtime_fault fault) {
    switch (fault) {
    case DQ_RUNTIME_FAULT_NONE:
        return "none";
    case DQ_RUNTIME_FAULT_BUS:
        return "bus";
    case DQ_RUNTIME_FAULT_DISPATCH:
        return "dispatch";
    case DQ_RUNTIME_FAULT_UNIMPLEMENTED:
        return "unimplemented";
    case DQ_RUNTIME_FAULT_RETURN_STACK:
        return "return-stack";
    case DQ_RUNTIME_FAULT_STOP:
        return "stop";
    default:
        return "unknown";
    }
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
 * the entry, `mov r0,#1; add r0,r0,#1; bx lr`. `lr` is 0, so the return
 * fetches at 0, which this bus does not map: a named bus refusal, not a
 * fabricated stop. */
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

/* The runtime must exist before an image can be loaded into it. With
 * --no-resolver nothing is registered, so the walk runs the app's own path
 * and must reproduce the console's stop. */
static int prepare(bool no_resolver) {
    if (!dq_game_runtime_init()) {
        fprintf(stderr, "error: game runtime init failed\n");
        return 0;
    }
    if (no_resolver) {
        return 1;
    }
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

static int walk(bool fixture, const char *sha, bool no_resolver) {

    /* "The handler records the write and changes nothing" is measured, not
     * asserted: the guest RAM window is digested before and after the prefix. */
    dq_bus *bus = dq_game_runtime_bus();
    char bus_before[DQ_SHA256_HEX + 1];
    char bus_after[DQ_SHA256_HEX + 1];
    if (bus == NULL ||
        dq_report_digest_memory(bus->ram, (size_t)bus->ram_size, bus_before) !=
            DQ_DIGEST_OK) {
        fprintf(stderr, "error: could not digest the bus before the walk\n");
        return 1;
    }

    /* The returned value is false when the walk ends in a fault, which is the
     * expected end; the interpreter's own counters say what happened. */
    const clock_t started = clock();
    (void)dq_game_runtime_enter_interpreted(ENTRY_PC, WALK_BUDGET);
    const double elapsed_ms =
        1000.0 * (double)(clock() - started) / (double)CLOCKS_PER_SEC;
    if (dq_report_digest_memory(bus->ram, (size_t)bus->ram_size, bus_after) !=
        DQ_DIGEST_OK) {
        fprintf(stderr, "error: could not digest the bus after the walk\n");
        return 1;
    }
    const bool bus_equal = strcmp(bus_before, bus_after) == 0;
    dq_interp *interp = dq_game_runtime_interp();
    dq_runtime *runtime = dq_game_runtime_state();
    if (!interp || !runtime) {
        fprintf(stderr, "error: the runtime has no interpreter after the walk\n");
        return 1;
    }

    /* `next` names what ended the walk: the refusal class (the interpreter's
     * own detail), `budget`/`stop` for the stop contract, or `returned` when
     * the entry handed control back to a bank. */
    const char *next = "returned";
    switch (runtime->fault) {
    case DQ_RUNTIME_FAULT_UNIMPLEMENTED:
        next = runtime->fault_detail != NULL ? runtime->fault_detail
                                            : "unimplemented";
        break;
    case DQ_RUNTIME_FAULT_BUS:
        next = "bus";
        break;
    case DQ_RUNTIME_FAULT_STOP:
        next = runtime->fault_detail != NULL ? runtime->fault_detail : "stop";
        break;
    case DQ_RUNTIME_FAULT_DISPATCH:
        next = "dispatch";
        break;
    case DQ_RUNTIME_FAULT_RETURN_STACK:
        next = "return-stack";
        break;
    case DQ_RUNTIME_FAULT_NONE:
    default:
        break;
    }

    /* The caller's budget is named as itself: the runtime's stop contract is
     * the caller's limit, never a stop of the guest. */
    const bool hit_budget = runtime->fault == DQ_RUNTIME_FAULT_STOP &&
                            interp->executed == WALK_BUDGET;
    printf("reset_walk: entry=0x%08X executed=%u next=%s next_pc=0x%08X "
           "fault_pc=0x%08X fault=%s cp15_reads=%u cp15_writes=%u "
           "cp15_refusals=%u recorded=%u last_write=0x%08X bus=%s "
           "resolver=%s image=%s host-only\n",
           (unsigned)ENTRY_PC, (unsigned)interp->executed, next,
           (unsigned)runtime->cpu->r[15], (unsigned)runtime->fault_pc,
           hit_budget ? "budget" : fault_name(runtime->fault), g_cp15_reads,
           g_cp15_writes, g_cp15_refusals, g_recorded_writes,
           (unsigned)g_last_written, bus_equal ? "equal" : "changed",
           no_resolver ? "none" : "test-configured", sha);
    /* The elapsed time is host timing, not guest state: it goes to stderr so
     * the deterministic text (the summary the scripts compare) never carries
     * a number that changes between two runs of the same image. */
    fprintf(stderr, "reset_walk: timing elapsed_ms=%.2f host-only\n",
            elapsed_ms);

    if (fixture) {
        const bool pass = interp->executed == 3u &&
                          runtime->fault == DQ_RUNTIME_FAULT_BUS &&
                          strcmp(next, "bus") == 0 && bus_equal;
        printf("reset_walk: fixture result=%s\n", pass ? "PASS" : "UNEXPECTED");
        return pass ? 0 : 1;
    }

    if (no_resolver) {
        /* The console's stop, exactly (CTR-122). A resolver in the walk can
         * only make the prefix go further; this mode says the app's own path
         * has not moved. */
        const bool exact = interp->executed == CONSOLE_EXECUTED &&
                           runtime->fault == DQ_RUNTIME_FAULT_UNIMPLEMENTED &&
                           strcmp(next, "coprocessor") == 0 &&
                           runtime->fault_pc == CONSOLE_FAULT_PC &&
                           g_recorded_writes == 0u && bus_equal;
        if (!exact) {
            printf("reset_walk: result=UNEXPECTED executed=%u next=%s "
                   "fault_pc=0x%08X reason=differs-from-the-console-stop\n",
                   (unsigned)interp->executed, next,
                   (unsigned)runtime->fault_pc);
            return 1;
        }
        printf("reset_walk: console-stop=equal\n");
        printf("reset_walk: result=PASS\n");
        return 0;
    }

    const bool inside = runtime->fault_pc >= DQ_GAME_RAM_BASE &&
                        runtime->fault_pc <
                            DQ_GAME_RAM_BASE + DQ_GAME_RAM_SIZE;
    /* Past the DTCM configuration write the prefix runs a finite
     * memory-init loop and then refuses by name (CTR-133). A budget end means
     * the raised bound was too small for this image: it is named as the
     * caller's limit and fails, never recorded as a refusal that did not
     * happen. */
    const bool named = runtime->fault == DQ_RUNTIME_FAULT_UNIMPLEMENTED;
    const bool budget = runtime->fault == DQ_RUNTIME_FAULT_STOP &&
                        interp->executed == WALK_BUDGET;
    const bool pass = interp->executed >= MIN_EXECUTED && named && inside &&
                      g_recorded_writes >= 1u && bus_equal;
    if (!pass) {
        printf("reset_walk: result=UNEXPECTED executed=%u next=%s fault_pc=0x%08X "
               "reason=%s\n",
               (unsigned)interp->executed, next, (unsigned)runtime->fault_pc,
               interp->executed < MIN_EXECUTED
                   ? "no-progress-past-the-dtcm-write"
                   : budget ? "budget-before-a-refusal"
                        : !named ? "no-named-refusal"
                                        : !inside ? "fault-outside-the-window"
                                                  : g_recorded_writes < 1u
                                                        ? "no-recorded-write"
                                                        : "the-bus-changed");
        return 1;
    }
    printf("reset_walk: result=PASS\n");
    return 0;
}

static int run_image(const char *path, bool no_resolver) {
    static uint8_t image[DQ_GAME_RAM_SIZE];
    if (!prepare(no_resolver)) {
        return 1;
    }
    FILE *file = fopen(path, "rb");
    if (!file) {
        printf("reset_walk: refused=image-open path=%s\n", path);
        return 2;
    }
    const size_t size = fread(image, 1, sizeof image, file);
    const int failed = ferror(file);
    const int extra = fgetc(file);
    fclose(file);
    if (failed || extra != EOF) {
        printf("reset_walk: refused=image-size path=%s bytes=%zu\n", path,
               size);
        return 2;
    }
    if (size == 0u) {
        printf("reset_walk: refused=image-size path=%s bytes=0\n", path);
        return 2;
    }

    uint8_t digest[20];
    char sha[41];
    dq_sha1(image, size, digest);
    hex(digest, sha);
    if (strcmp(sha, EXPECTED_IMAGE_SHA1) != 0) {
        printf("reset_walk: refused=image-identity image=%s expected=%s\n", sha,
               EXPECTED_IMAGE_SHA1);
        return 2;
    }
    if (!dq_game_runtime_load_image(image, size)) {
        printf("reset_walk: refused=image-load bytes=%zu\n", size);
        return 2;
    }
    return walk(false, sha, no_resolver);
}

static int run_fixture(bool no_resolver) {
    static uint8_t image[0x1000u];
    if (!prepare(no_resolver)) {
        return 1;
    }
    build_fixture(image, sizeof image);
    if (!dq_game_runtime_load_image(image, sizeof image)) {
        printf("reset_walk: refused=fixture-load\n");
        return 2;
    }
    return walk(true, "fixture", no_resolver);
}

int main(int argc, char **argv) {
    const char *arm9 = NULL;
    bool fixture = false;
    bool no_resolver = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--arm9") == 0 && i + 1 < argc) {
            arm9 = argv[++i];
        } else if (strcmp(argv[i], "--fixture") == 0) {
            fixture = true;
        } else if (strcmp(argv[i], "--no-resolver") == 0) {
            no_resolver = true;
        } else {
            fprintf(stderr,
                    "usage: reset_walk --arm9 PATH | --fixture "
                    "[--no-resolver]\n");
            return 2;
        }
    }
    if ((arm9 == NULL) == !fixture) {
        fprintf(stderr, "usage: reset_walk --arm9 PATH | --fixture "
                        "[--no-resolver]\n");
        return 2;
    }
    return arm9 != NULL ? run_image(arm9, no_resolver)
                        : run_fixture(no_resolver);
}
