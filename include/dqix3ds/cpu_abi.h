/* Compile-time proof that a generated CPU-state type is layout-identical to
 * `dq_guest_cpu`.
 *
 * Include the header that defines the external type first (for ndsrecomp this
 * is `runtime_arm_types.h`), then this one, then invoke the macro at file scope
 * in the translation unit that performs the cast:
 *
 *     #include "runtime_arm_types.h"
 *     #include "dqix3ds/cpu_abi.h"
 *     DQ_CPU_ABI_ASSERT(ArmCpuState)
 *
 * Any divergence in size, field order, field width or padding becomes a build
 * error instead of a runtime register/memory corruption. The invocation is a
 * declaration, so terminate it with a semicolon.
 */
#ifndef DQIX3DS_CPU_ABI_H
#define DQIX3DS_CPU_ABI_H

#include <stddef.h>

#include "dqix3ds/guest_cpu.h"

#define DQ_CPU_ABI_ASSERT(TYPE)                                              \
    DQ_CPU_STATIC_ASSERT(sizeof(TYPE) == sizeof(dq_guest_cpu),               \
                         #TYPE " size differs from dq_guest_cpu");           \
    DQ_CPU_STATIC_ASSERT(offsetof(TYPE, R) == offsetof(dq_guest_cpu, r),     \
                         #TYPE ".R offset differs from dq_guest_cpu.r");     \
    DQ_CPU_STATIC_ASSERT(offsetof(TYPE, cpsr) == offsetof(dq_guest_cpu, cpsr), \
                         #TYPE ".cpsr offset differs");                      \
    DQ_CPU_STATIC_ASSERT(                                                   \
        offsetof(TYPE, banked_sp) == offsetof(dq_guest_cpu, banked_sp),      \
        #TYPE ".banked_sp offset differs");                                  \
    DQ_CPU_STATIC_ASSERT(                                                   \
        offsetof(TYPE, banked_lr) == offsetof(dq_guest_cpu, banked_lr),      \
        #TYPE ".banked_lr offset differs");                                  \
    DQ_CPU_STATIC_ASSERT(                                                   \
        offsetof(TYPE, banked_spsr) == offsetof(dq_guest_cpu, banked_spsr),  \
        #TYPE ".banked_spsr offset differs");                                \
    DQ_CPU_STATIC_ASSERT(                                                   \
        offsetof(TYPE, r8_12_user) == offsetof(dq_guest_cpu, r8_12_user),    \
        #TYPE ".r8_12_user offset differs");                                 \
    DQ_CPU_STATIC_ASSERT(                                                   \
        offsetof(TYPE, r8_12_fiq) == offsetof(dq_guest_cpu, r8_12_fiq),      \
        #TYPE ".r8_12_fiq offset differs")

#endif /* DQIX3DS_CPU_ABI_H */
