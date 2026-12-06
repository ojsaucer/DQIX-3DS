/* A hand-written stand-in for an emitted ndsrecomp bank, for the M2_RUNTIME
 * section 3 step 1 boundary (ABI compile/link against the bridge).
 *
 * It contains no game bytes, no extracted assets and no generated source: the
 * two bodies below only call the runtime ABI helpers the CTR bridge defines
 * (`include/dqix3ds/generated_runtime.h`), touch the bridge-owned `g_cpu`, and
 * dispatch through a lookup callback shaped like the emitted one. It is not
 * "the" bank and proves nothing about game code: the wide bank and the reset
 * bank remain the real ones (CTR-016, CTR-050).
 *
 * This translation unit is compiled twice by the gate:
 *   - for ARMv6K/VFPv2 (hard-float) and partially linked with the bridge
 *     sources, so every symbol it references must be defined;
 *   - natively, with `bridge_probe.c`, so the same bank runs through the real
 *     runtime and the guest window can be scanned for host pointers.
 */
#include "dqix3ds/generated_runtime.h"

/* Defined by the bridge (src/core/game_runtime.c), never by this file. */
extern dq_guest_cpu g_cpu;

#define SYNTHETIC_ENTRY 0x02000000u
#define SYNTHETIC_LEAF 0x02000010u
#define SYNTHETIC_RETURN (SYNTHETIC_ENTRY + 4u)

static void synthetic_entry(void);
static void synthetic_leaf(void);

/* Generated shape: a void body with no context argument, reaching the ABI
 * helpers through the active runtime. */
static void synthetic_entry(void) {
    if (!arm_cond_passes(0xEu)) { /* AL */
        return;
    }
    const uint32_t value = g_cpu.r[0] + 1u;
    g_cpu.r[0] = value;
    g_cpu.r[1] = arm_shift_lsl(value, 2u, 0);
    arm_set_nz(value);
    dq_runtime_dispatch(dq_runtime_active(), SYNTHETIC_LEAF, true);
}

static void synthetic_leaf(void) {
    dq_runtime *rt = dq_runtime_active();
    if (!rt) {
        return;
    }
    dq_runtime_call_push(rt, SYNTHETIC_RETURN);
    (void)dq_runtime_call_should_return(rt, SYNTHETIC_RETURN);
    arm_set_nzcv_add(1u, 2u, 3u);
    /* CP15 CRn 7: the bridge's documented cache-maintenance no-op. */
    runtime_coproc_write(15u, 0u, 7u, 10u, 0u, 0u);
}

static bool synthetic_lookup(void *context, uint32_t addr, unsigned thumb,
                             void (**out_fn)(void)) {
    (void)context;
    if (thumb != 0u) {
        return false;
    }
    switch (addr) {
    case SYNTHETIC_ENTRY:
        *out_fn = synthetic_entry;
        return true;
    case SYNTHETIC_LEAF:
        *out_fn = synthetic_leaf;
        return true;
    default:
        return false;
    }
}

const dq_generated_bank g_synthetic_bank = {
    "synthetic-bridge",
    synthetic_lookup,
    NULL,
    2u,
};

/* The host addresses the guest window must never contain: the bank object and
 * its three functions. Returned as objects so the probe needs no non-standard
 * function-pointer cast of its own. */
unsigned dq_synthetic_host_addresses(const void *const **addresses) {
    static const void *const k_addresses[] = {
        (const void *)&g_synthetic_bank,
        (const void *)synthetic_entry,
        (const void *)synthetic_leaf,
        (const void *)synthetic_lookup,
    };
    *addresses = k_addresses;
    return (unsigned)(sizeof k_addresses / sizeof k_addresses[0]);
}

#ifdef DQ_INJECT_UNRESOLVED
/* Negative control only (--inject-unresolved): nothing defines this symbol,
 * so the gate must fail loudly and name it. Never defined in a normal build. */
extern void dq_never_defined(void);
void (*g_injected_hole)(void) = dq_never_defined;
#endif
