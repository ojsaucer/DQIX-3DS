/* Host probe for the M2_RUNTIME section 3 step 1 boundary.
 *
 * Runs the synthetic bank (tools/ctr016/synthetic_bank.c) through the real
 * bridge runtime (src/core/game_runtime.c), checks the guest state it leaves,
 * and then scans the whole guest-visible memory window for host code or object
 * addresses. A guest window must hold guest addresses only; a host pointer
 * reachable by guest code would be a host escape.
 *
 * This is host evidence only: it does not boot a game, run real generated
 * code, or say anything about hardware.
 */
#include "dqix3ds/game_runtime.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

extern const dq_generated_bank g_synthetic_bank;
unsigned dq_synthetic_host_addresses(const void *const **addresses);

static int g_failures;

static void check(bool ok, const char *what) {
    if (!ok) {
        printf("bridge_probe: FAIL %s\n", what);
        g_failures++;
    }
}

/* Counts 32-bit words in [base, base + size) that equal a host address, as a
 * 32-bit value or as one half of a `sizeof(void *)`-wide value. */
static unsigned scan_window(dq_bus *bus, uint32_t base, uint32_t size,
                           const uintptr_t *host, unsigned host_count,
                           unsigned *unreadable) {
    unsigned hits = 0u;
    for (uint32_t offset = 0u; offset + 4u <= size; offset += 4u) {
        uint32_t low = 0u;
        if (!dq_bus_read32(bus, base + offset, &low)) {
            (*unreadable)++;
            continue;
        }
        uint32_t high = 0u;
        const bool has_high = offset + 8u <= size &&
                              dq_bus_read32(bus, base + offset + 4u, &high);
        for (unsigned i = 0u; i < host_count; ++i) {
            if ((uintptr_t)low == host[i]) {
                hits++;
            }
            if (sizeof(uintptr_t) == 8u && has_high) {
                const uintptr_t wide = (uintptr_t)low | ((uintptr_t)high << 32);
                if (wide == host[i]) {
                    hits++;
                }
            }
        }
    }
    return hits;
}

int main(void) {
    const void *const *host_objects = NULL;
    const unsigned host_count = dq_synthetic_host_addresses(&host_objects);
    uintptr_t host[8];
    if (host_count > 8u) {
        return 2;
    }
    for (unsigned i = 0u; i < host_count; ++i) {
        host[i] = (uintptr_t)host_objects[i];
    }

    check(dq_game_runtime_init(), "game runtime init");
    check(dq_game_runtime_register_bank(&g_synthetic_bank), "bank registration");
    check(dq_game_runtime_reset(), "guest reset");

    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    dq_runtime *rt = dq_game_runtime_state();
    check(cpu != NULL && rt != NULL, "runtime state");

    check(dq_game_runtime_enter(0x02000000u), "entry dispatch");
    if (cpu && rt) {
        check(cpu->r[15] == 0x02000010u, "PC followed the dispatch");
        check(cpu->r[0] == 1u, "generated body ran");
        check(cpu->r[1] == 4u, "shift helper");
        check((cpu->cpsr & DQ_CPSR_Z_BIT) == 0u, "flag helper");
        check(rt->fault == DQ_RUNTIME_FAULT_NONE, "no fault recorded");
        check(rt->dispatches == 2u, "two dispatches");
        check(rt->exchanges == 2u, "two CPSR.T exchanges");
        check(rt->pushes == 1u && rt->returns == 1u, "call-return stack");
        check(rt->return_depth == 0u, "return stack drained");
        check(rt->misses == 0u, "no dispatch miss");
    }

    unsigned unreadable = 0u;
    const unsigned main_hits =
        scan_window(dq_game_runtime_bus(), DQ_GAME_RAM_BASE, DQ_GAME_RAM_SIZE,
                    host, host_count, &unreadable);
    const unsigned mirror_hits =
        scan_window(dq_game_runtime_bus(), DQ_GAME_RAM_MIRROR_0,
                    DQ_GAME_RAM_SIZE, host, host_count, &unreadable);
    check(unreadable == 0u, "guest window fully readable");
    check(main_hits == 0u, "no host pointer in guest main RAM");
    check(mirror_hits == 0u, "no host pointer in the guest RAM mirror");

    const unsigned words = (DQ_GAME_RAM_SIZE / 4u) * 2u;
    printf("bridge_probe: pc=0x%08X r0=%u r1=%u dispatches=%u fault=%d\n",
           cpu ? (unsigned)cpu->r[15] : 0u, cpu ? (unsigned)cpu->r[0] : 0u,
           cpu ? (unsigned)cpu->r[1] : 0u, rt ? rt->dispatches : 0u,
           rt ? (int)rt->fault : -1);
    printf("bridge_probe: host_addresses=%u scanned_words=%u hits=%u "
           "unreadable=%u scan=%s\n",
           host_count, words, main_hits + mirror_hits, unreadable,
           g_failures == 0 ? "pass" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
