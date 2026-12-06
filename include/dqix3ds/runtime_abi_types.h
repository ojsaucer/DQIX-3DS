/* Struct layouts of the ndsrecomp runtime ABI the CTR bridge implements.
 *
 * Split from `runtime_abi.h` so `tools/ctr016/runtime_abi_probe.c` can include
 * this header and the reference `runtime_arm.h` in one translation unit (a
 * types-only TU: no function or global declarations, so nothing conflicts)
 * and prove the layouts are equal on ARMv6K.
 */
#ifndef DQIX3DS_RUNTIME_ABI_TYPES_H
#define DQIX3DS_RUNTIME_ABI_TYPES_H

#include <stdint.h>

/* One fast-map window, layout-compatible with the reference `NdsBusFastWin`
 * (two byte pointers, one generation pointer, one mirror mask). `data` is
 * NULL when the window is not fast-servable. The bridge owns no fast path
 * yet, so every window stays NULL unless generated code publishes one. */
typedef struct dq_runtime_bus_fast_win {
    uint8_t *data;
    uint8_t *written;
    uint32_t *gen;
    uint32_t mask;
} dq_runtime_bus_fast_win;

/* One per-callsite direct-link slot, layout-compatible with the reference
 * `NdsLinkSlot`. The bridge never fills one: every transfer is dispatched
 * literally, which is always correct. */
typedef struct dq_runtime_link_slot {
    void (*fn)(void);
    uint32_t key;
    uint32_t target_pc;
    const void *guard;
} dq_runtime_link_slot;

#if defined(__arm__)
_Static_assert(sizeof(void *) == 4u,
               "the runtime ABI is an ARM32 interface");
_Static_assert(sizeof(dq_runtime_bus_fast_win) == 16u,
               "NdsBusFastWin is four 32-bit words");
_Static_assert(sizeof(dq_runtime_link_slot) == 16u,
               "NdsLinkSlot is four 32-bit words");
#endif

#endif /* DQIX3DS_RUNTIME_ABI_TYPES_H */
