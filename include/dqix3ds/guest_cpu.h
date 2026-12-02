/* Minimal ARM9 guest CPU state.
 *
 * This module models the architectural register state only. It does not decode
 * or execute instructions, access guest memory, take exceptions, or model
 * exception-entry/return timing. The active r13/r14 window is swapped when a
 * mode change is requested; the banked storage is intentionally plain arrays so
 * the layout is visible and testable.
 *
 * User and System share one bank. FIQ has banked r8-r12 in addition to its own
 * SP/LR bank. SPSR storage exists only for the exception modes (FIQ, IRQ,
 * Supervisor, Abort and Undefined); User and System have no SPSR.
 *
 * ABI contract (DQ-CPU-ABI-1): the struct below is byte-for-byte the generated
 * `ArmCpuState` layout from the ndsrecomp runtime:
 *
 *   uint32_t R[16]; cpsr; banked_sp[6]; banked_lr[6]; banked_spsr[6];
 *   uint32_t r8_12_user[5]; r8_12_fiq[5];
 *
 * i.e. 45 contiguous uint32 words, 180 bytes, alignment 4, no padding. There is
 * no bookkeeping field: the generated code writes this object directly, so any
 * extra member would shift every word. Validity is therefore derived from the
 * CPSR mode bits (a zeroed struct is rejected because mode 0 is not a legal ARM
 * mode), never from a separate initialization flag.
 *
 * `include/dqix3ds/cpu_abi.h` provides DQ_CPU_ABI_ASSERT(), which fails the
 * build if the external type and this one ever diverge. Cast through
 * dq_cpu_bind() rather than writing ad-hoc pointer casts.
 */
#ifndef DQIX3DS_GUEST_CPU_H
#define DQIX3DS_GUEST_CPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_CPU_REGISTER_COUNT 16u
#define DQ_CPU_BANK_COUNT 6u

/* Words in the guest-visible state, and its byte size. */
#define DQ_CPU_STATE_WORDS 45u
#define DQ_CPU_ABI_BYTES (DQ_CPU_STATE_WORDS * 4u)

#define DQ_CPSR_N_BIT (1u << 31)
#define DQ_CPSR_Z_BIT (1u << 30)
#define DQ_CPSR_C_BIT (1u << 29)
#define DQ_CPSR_V_BIT (1u << 28)
#define DQ_CPSR_Q_BIT (1u << 27)
#define DQ_CPSR_I_BIT (1u << 7)
#define DQ_CPSR_F_BIT (1u << 6)
#define DQ_CPSR_T_BIT (1u << 5)
#define DQ_CPSR_MODE_MASK 0x1Fu

/* ARM reset state: Supervisor, ARM instruction set, IRQ/FIQ disabled. */
#define DQ_CPU_CPSR_RESET 0x000000D3u

typedef enum dq_cpu_mode {
    DQ_CPU_MODE_USER = 0x10,
    DQ_CPU_MODE_FIQ = 0x11,
    DQ_CPU_MODE_IRQ = 0x12,
    DQ_CPU_MODE_SUPERVISOR = 0x13,
    DQ_CPU_MODE_ABORT = 0x17,
    DQ_CPU_MODE_UNDEFINED = 0x1B,
    DQ_CPU_MODE_SYSTEM = 0x1F
} dq_cpu_mode;

typedef enum dq_cpu_bank {
    DQ_CPU_BANK_USER = 0,
    DQ_CPU_BANK_FIQ = 1,
    DQ_CPU_BANK_IRQ = 2,
    DQ_CPU_BANK_SUPERVISOR = 3,
    DQ_CPU_BANK_ABORT = 4,
    DQ_CPU_BANK_UNDEFINED = 5
} dq_cpu_bank;

/* Field order and offsets are the generated-code ABI; do not insert, reorder or
 * resize any member. Renaming is allowed via cpu_abi.h only together with the
 * matching offsetof asserts. */
typedef struct dq_guest_cpu {
    uint32_t r[DQ_CPU_REGISTER_COUNT]; /* 0x00 */
    uint32_t cpsr;                     /* 0x40 */

    uint32_t banked_sp[DQ_CPU_BANK_COUNT];   /* 0x44 */
    uint32_t banked_lr[DQ_CPU_BANK_COUNT];   /* 0x5c */
    uint32_t banked_spsr[DQ_CPU_BANK_COUNT]; /* 0x74 */
    uint32_t r8_12_user[5];                  /* 0x8c */
    uint32_t r8_12_fiq[5];                   /* 0xa0 */
} dq_guest_cpu;                              /* 0xb4 = 180 bytes */

#if defined(__cplusplus)
#define DQ_CPU_STATIC_ASSERT(condition, message) static_assert(condition, message)
#else
#define DQ_CPU_STATIC_ASSERT(condition, message) _Static_assert(condition, message)
#endif

DQ_CPU_STATIC_ASSERT(sizeof(uint32_t) == 4u,
                     "guest CPU ABI assumes 32-bit uint32_t");
DQ_CPU_STATIC_ASSERT(sizeof(dq_guest_cpu) == DQ_CPU_ABI_BYTES,
                     "dq_guest_cpu must be exactly 45 words");
DQ_CPU_STATIC_ASSERT(offsetof(dq_guest_cpu, r) == 0u, "r must be at 0x00");
DQ_CPU_STATIC_ASSERT(offsetof(dq_guest_cpu, cpsr) == 0x40u,
                     "cpsr must be at 0x40");
DQ_CPU_STATIC_ASSERT(offsetof(dq_guest_cpu, banked_sp) == 0x44u,
                     "banked_sp must be at 0x44");
DQ_CPU_STATIC_ASSERT(offsetof(dq_guest_cpu, banked_lr) == 0x5cu,
                     "banked_lr must be at 0x5c");
DQ_CPU_STATIC_ASSERT(offsetof(dq_guest_cpu, banked_spsr) == 0x74u,
                     "banked_spsr must be at 0x74");
DQ_CPU_STATIC_ASSERT(offsetof(dq_guest_cpu, r8_12_user) == 0x8cu,
                     "r8_12_user must be at 0x8c");
DQ_CPU_STATIC_ASSERT(offsetof(dq_guest_cpu, r8_12_fiq) == 0xa0u,
                     "r8_12_fiq must be at 0xa0");

/* Reset to Supervisor/ARM with I and F set and all registers/storage zero.
 * Returns false for a NULL pointer. */
bool dq_cpu_init(dq_guest_cpu *cpu);

/* Alias for dq_cpu_init, provided for call sites that distinguish a reset from
 * initial construction. */
bool dq_cpu_reset(dq_guest_cpu *cpu);

/* True when the CPSR mode bits hold one of the seven legal ARM modes. This is
 * also the "bound to usable state" test for storage owned by generated code. */
bool dq_cpu_is_initialized(const dq_guest_cpu *cpu);

/* The only sanctioned cast point between generated-code storage
 * (`ArmCpuState *g_cpu`) and this API. `arm_cpu_state` must address at least
 * DQ_CPU_ABI_BYTES of storage that is layout-identical to dq_guest_cpu (proved
 * by DQ_CPU_ABI_ASSERT). Returns NULL for a NULL pointer or illegal CPSR mode.
 * Does not read or write any other byte. */
dq_guest_cpu *dq_cpu_bind(void *arm_cpu_state);

/* Returns the current mode, or 0 when the CPU is not initialized/has an
 * invalid mode. */
dq_cpu_mode dq_cpu_get_mode(const dq_guest_cpu *cpu);

/* Switches the active bank without changing any flags. The requested mode must
 * be one of the seven ARM modes. Returns false, leaving the state unchanged,
 * for a NULL/uninitialized CPU or an invalid mode. */
bool dq_cpu_set_mode(dq_guest_cpu *cpu, dq_cpu_mode mode);

/* Maps a mode to its SP/LR bank. User and System both map to
 * DQ_CPU_BANK_USER. Returns DQ_CPU_BANK_COUNT for an invalid mode. */
dq_cpu_bank dq_cpu_bank_for_mode(dq_cpu_mode mode);

/* Read/write r0-r15. `index` must be 0..15; `out`/the CPU must be non-NULL and
 * initialized. Writes to r13/r14 change the active window, not the saved bank,
 * until a mode change stores it. */
bool dq_cpu_get_reg(const dq_guest_cpu *cpu, unsigned index, uint32_t *out);
bool dq_cpu_set_reg(dq_guest_cpu *cpu, unsigned index, uint32_t value);

/* Read/write the complete CPSR word. dq_cpu_set_cpsr validates the mode bits
 * before changing anything. Flags not modeled by this container are preserved
 * as supplied. */
bool dq_cpu_get_cpsr(const dq_guest_cpu *cpu, uint32_t *out);
bool dq_cpu_set_cpsr(dq_guest_cpu *cpu, uint32_t value);

/* SPSR access for exception modes only. User and System have no SPSR and these
 * return false. The selected mode does not have to be the current mode. */
bool dq_cpu_get_spsr(const dq_guest_cpu *cpu, dq_cpu_mode mode, uint32_t *out);
bool dq_cpu_set_spsr(dq_guest_cpu *cpu, dq_cpu_mode mode, uint32_t value);

/* ARM condition-code evaluation. `condition` is 0..15; 15 (NV/reserved) is
 * never passed. Returns false for a NULL/uninitialized CPU or condition > 15. */
bool dq_cpu_condition_passed(const dq_guest_cpu *cpu, unsigned condition);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_GUEST_CPU_H */
