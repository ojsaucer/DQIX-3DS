/* Compile-only ABI layout probe: the bridge's runtime ABI must have the
 * reference's struct layouts on ARMv6K, or a generated bank would write the
 * wrong words. Only the types header is included (no functions or globals),
 * so the reference declarations do not conflict with ours.
 *
 * Compiled (never run) by `tools/ctr016/check_bridge_link.sh --bank`. A
 * drift in either size or field offset fails the build. Function and global
 * compatibility is proven separately by compiling the implementation with
 * `DQ_RUNTIME_ABI_REFERENCE_SIGNATURES`. No game bytes, no behaviour.
 */
#include <stddef.h>

#include "runtime_arm.h"

#include "dqix3ds/runtime_abi_types.h"

_Static_assert(sizeof(NdsBusFastWin) == sizeof(dq_runtime_bus_fast_win),
               "NdsBusFastWin size differs from the bridge mirror");
_Static_assert(offsetof(NdsBusFastWin, data) ==
                   offsetof(dq_runtime_bus_fast_win, data),
               "NdsBusFastWin.data offset differs");
_Static_assert(offsetof(NdsBusFastWin, written) ==
                   offsetof(dq_runtime_bus_fast_win, written),
               "NdsBusFastWin.written offset differs");
_Static_assert(offsetof(NdsBusFastWin, gen) ==
                   offsetof(dq_runtime_bus_fast_win, gen),
               "NdsBusFastWin.gen offset differs");
_Static_assert(offsetof(NdsBusFastWin, mask) ==
                   offsetof(dq_runtime_bus_fast_win, mask),
               "NdsBusFastWin.mask offset differs");

_Static_assert(sizeof(NdsLinkSlot) == sizeof(dq_runtime_link_slot),
               "NdsLinkSlot size differs from the bridge mirror");
_Static_assert(offsetof(NdsLinkSlot, fn) ==
                   offsetof(dq_runtime_link_slot, fn),
               "NdsLinkSlot.fn offset differs");
_Static_assert(offsetof(NdsLinkSlot, key) ==
                   offsetof(dq_runtime_link_slot, key),
               "NdsLinkSlot.key offset differs");
_Static_assert(offsetof(NdsLinkSlot, target_pc) ==
                   offsetof(dq_runtime_link_slot, target_pc),
               "NdsLinkSlot.target_pc offset differs");
_Static_assert(offsetof(NdsLinkSlot, guard) ==
                   offsetof(dq_runtime_link_slot, guard),
               "NdsLinkSlot.guard offset differs");

typedef int dq_runtime_abi_probe_translation_unit;
