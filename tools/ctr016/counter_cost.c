/* What does the per-instruction counter cost on the host? (CTR-216, priorities 5/7)
 *
 * The emitted bank carries, per guest instruction:
 *
 *   if (runtime_should_yield()) return;      -> g_insn_count[active] vs fast limit
 *   ++g_insn_count[g_nds_active];            -> 64-bit global read-modify-write
 *   if (g_insn_hook_armed) runtime_insn_slow();
 *
 * NDS_STATIC_CPU folds the index, so the middle line is a load/add/store to an
 * absolute address. Before rewriting the emitter (a register-local counter has
 * to flush at every emitted `return`), this measures the two shapes over the
 * reset path's instruction count: 604,710, the number the --irq-entry gate
 * retires, so the result is sized for the workload it would speed up.
 *
 * This is a host micro-benchmark of the counter shape. It is NOT a game
 * benchmark, NOT a target measurement, and says nothing about ARM11.
 *
 * Build and run:  cc -O2 -o build/tmp/counter_cost tools/ctr016/counter_cost.c
 *                 ./build/tmp/counter_cost
 */
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define INSNS 604710u
#define REPEATS 2000u

/* The emitted shape: one 64-bit global RMW per guest instruction, plus the
 * hook-flag load the emitter also performs. */
volatile uint64_t g_insn_count[2];
volatile uint32_t g_insn_hook_armed;
static const uint64_t kLimit = (uint64_t)1 << 40;

static unsigned long long shape_global(void) {
    unsigned long long acc = 0;
    for (unsigned r = 0; r < REPEATS; ++r) {
        for (unsigned i = 0; i < INSNS; ++i) {
            if (g_insn_count[0] >= kLimit) return 0;
            ++g_insn_count[0];
            if (g_insn_hook_armed) acc += g_insn_hook_armed;
        }
        g_insn_count[0] = 0;
    }
    return acc;
}

/* The register-local shape: the counter lives in a register and is written
 * back only when it reaches the limit (the observer) or before a return. */
static unsigned long long shape_local(void) {
    unsigned long long acc = 0;
    for (unsigned r = 0; r < REPEATS; ++r) {
        uint64_t local = 0;
        for (unsigned i = 0; i < INSNS; ++i) {
            if (++local >= kLimit) {
                g_insn_count[0] = local;
                local = 0;
            }
            if (g_insn_hook_armed) acc += g_insn_hook_armed;
        }
        /* the body exit flush */
        g_insn_count[0] = local;
    }
    return acc;
}

static double now_ms(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

int main(void) {
    const unsigned long long total = (unsigned long long)INSNS * REPEATS;
    /* Warm both shapes so the first pass is not measured cold. */
    (void)shape_global();
    (void)shape_local();

    const double t0 = now_ms();
    const unsigned long long a = shape_global();
    const double t1 = now_ms();
    const unsigned long long b = shape_local();
    const double t2 = now_ms();

    const double g_ns = (t1 - t0) * 1e6 / (double)total;
    const double l_ns = (t2 - t1) * 1e6 / (double)total;
    printf("counter_cost: guest-instructions=%llu per-run=%u shape=global %.4f "
           "ns/insn shape=local %.4f ns/insn delta=%+.1f%% (acc %llu/%llu)\n",
           total, INSNS, g_ns, l_ns, (l_ns - g_ns) / g_ns * 100.0, a, b);
    return 0;
}
