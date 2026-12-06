/* The bridge side of the ndsrecomp runtime ABI (M2-101).
 *
 * A generated bank is compiled against the reference `runtime_arm.h` and
 * references 52 symbols the bridge did not define (CTR-077); the other two
 * flag updaters and `g_cpu` are already the bridge's. This unit supplies the
 * rest with the reference's names, signatures and struct layouts — an
 * interface mirror, not ported code (see `include/dqix3ds/runtime_abi.h`).
 *
 * Everything here runs on the application's own runtime, CPU and bus. No
 * interpreter is added, no generated body is cached, and no DS timing is
 * claimed: a dispatch miss, a failed bus access and an ARM7 timing helper
 * each stop the slice by name instead of returning a plausible value.
 *
 * In a `SMOKE_BANK` build `src/m2/smoke_bank.c` is the test oracle that
 * defines these symbols, so this unit compiles to nothing there.
 */
#if defined(DQ_SMOKE_BANK)
typedef int dq_runtime_abi_in_smoke_build;
#else

#if defined(DQ_RUNTIME_ABI_REFERENCE_SIGNATURES)
/* Compile-only cross-check (never a shipped build): the reference header
 * declares every exported global and function below, so any wrong name,
 * parameter type or return type is a compiler error here. It is compiled by
 * tools/ctr016/check_bridge_link.sh --bank with the reference includes. */
#include "runtime_arm.h"
typedef NdsCpu abi_cpu;
typedef NdsBusFastWin abi_fast_win;
typedef NdsLinkSlot abi_link_slot;
#else
#include "dqix3ds/runtime_abi.h"
typedef int abi_cpu;
typedef dq_runtime_bus_fast_win abi_fast_win;
typedef dq_runtime_link_slot abi_link_slot;
#endif

#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/memory.h"

/* ── Generated-code globals ────────────────────────────────────────── */

abi_cpu g_nds_active = 0;
uint64_t g_insn_count[2];
uint32_t g_insn_hook_armed;
uint32_t g_runtime_deep_trace = 1u;
unsigned long long g_runtime_cycles;
unsigned long long g_nds_fast_limit;
unsigned char g_nds_unwinding;
uint32_t g_last_data_addr[2];
uint32_t g_last_code_pc[2];
uint32_t g_memt_itcm_limit;
uint32_t g_memt_dtcm_base;
uint32_t g_memt_dtcm_size;
uint8_t g_cp15_dcache_page[1u << 17];
uint8_t g_cp15_icache_page[1u << 17];
uint32_t g_cp15_class_ready;
uint32_t g_cp15_timing_generation = 1u;
uint32_t g_arm9_code_pub_gen = 1u;
uint32_t g_arm9_code_class_shift;
uint32_t g_arm9_itcm_code_limit;
uint32_t g_runtime_live_transfer_trace;
abi_fast_win g_busf_main;
abi_fast_win g_busf_wram_lo[2];
abi_fast_win g_busf_wram_hi[2];
abi_fast_win g_busf_itcm;
abi_fast_win g_busf_dtcm;
uint32_t g_busf_itcm_limit;
uint32_t g_busf_dtcm_base;
uint32_t g_busf_dtcm_limit;

/* ── Internal helpers ─────────────────────────────────────────────── */

/* The active CPU's index into the per-CPU arrays. The bridge has no second
 * core running, so an unexpected selector reads as the ARM9 slot. */
static unsigned abi_cpu_index(void) {
    return g_nds_active == 1 ? 1u : 0u;
}

static dq_runtime *abi_runtime(void) {
    return dq_runtime_active();
}

/* Literal dispatch: interworking (CPSR.T from the target's bit 0), exactly
 * the reference's BX/BLX path. A link slot takes this path too, which is
 * the reference's documented direct-link-disabled behaviour. */
static void abi_dispatch(uint32_t target_pc) {
    dq_runtime *rt = abi_runtime();
    if (rt) {
        dq_runtime_dispatch(rt, target_pc, true);
    }
}

/* ── Bus helpers ──────────────────────────────────────────────────── */

uint8_t bus_read_u8_slow(uint32_t addr) {
    dq_runtime *rt = abi_runtime();
    uint8_t value = 0u;
    if (!rt || !rt->bus || !dq_bus_read8(rt->bus, addr, &value)) {
        if (rt) {
            dq_runtime_bus_fault(rt, addr, 8u, false);
        }
        return 0u;
    }
    return value;
}

uint16_t bus_read_u16_slow(uint32_t addr) {
    dq_runtime *rt = abi_runtime();
    uint16_t value = 0u;
    if (!rt || !rt->bus || !dq_bus_read16(rt->bus, addr, &value)) {
        if (rt) {
            dq_runtime_bus_fault(rt, addr, 16u, false);
        }
        return 0u;
    }
    return value;
}

uint32_t bus_read_u32_slow(uint32_t addr) {
    dq_runtime *rt = abi_runtime();
    uint32_t value = 0u;
    if (!rt || !rt->bus || !dq_bus_read32(rt->bus, addr, &value)) {
        if (rt) {
            dq_runtime_bus_fault(rt, addr, 32u, false);
        }
        return 0u;
    }
    return value;
}

void bus_write_u8_slow(uint32_t addr, uint8_t value) {
    dq_runtime *rt = abi_runtime();
    if (!rt || !rt->bus || !dq_bus_write8(rt->bus, addr, value)) {
        if (rt) {
            dq_runtime_bus_fault(rt, addr, 8u, true);
        }
    }
}

void bus_write_u16_slow(uint32_t addr, uint16_t value) {
    dq_runtime *rt = abi_runtime();
    if (!rt || !rt->bus || !dq_bus_write16(rt->bus, addr, value)) {
        if (rt) {
            dq_runtime_bus_fault(rt, addr, 16u, true);
        }
    }
}

void bus_write_u32_slow(uint32_t addr, uint32_t value) {
    dq_runtime *rt = abi_runtime();
    if (!rt || !rt->bus || !dq_bus_write32(rt->bus, addr, value)) {
        if (rt) {
            dq_runtime_bus_fault(rt, addr, 32u, true);
        }
    }
}

/* ── Cycle helpers: deterministic accounting, not DS timing ────────── */

uint32_t runtime_mem_cycles_slow(uint32_t addr, uint32_t width,
                                uint32_t sequential) {
    (void)addr;
    (void)width;
    (void)sequential;
    return 1u;
}

uint32_t runtime_code_cycles(uint32_t addr) {
    (void)addr;
    return 1u;
}

uint32_t runtime_mul_cycles(uint32_t a, uint32_t b, uint32_t c) {
    (void)a;
    (void)b;
    (void)c;
    return 1u;
}

uint32_t arm9_refill_cycles(uint32_t target) {
    (void)target;
    return 1u;
}

uint32_t arm7_refill_cycles(uint32_t target) {
    (void)target;
    dq_runtime *rt = abi_runtime();
    if (rt) {
        dq_runtime_note_unimplemented(rt, rt->cpu ? rt->cpu->r[15] : 0u);
    }
    return 0u;
}

uint32_t arm7_cycle_combine(uint32_t flat_cycles, uint32_t num_d,
                           uint32_t is_load, uint32_t has_internal) {
    (void)is_load;
    (void)has_internal;
    dq_runtime *rt = abi_runtime();
    if (rt) {
        dq_runtime_note_unimplemented(rt, rt->cpu ? rt->cpu->r[15] : 0u);
    }
    return flat_cycles + num_d;
}

/* ── Dispatch ─────────────────────────────────────────────────────── */

void runtime_dispatch(uint32_t target_pc) {
    abi_dispatch(target_pc);
}

void runtime_dispatch_with_exchange(uint32_t target_pc) {
    abi_dispatch(target_pc);
}

void runtime_dispatch_bad_entry(uint32_t target_pc) {
    dq_runtime *rt = abi_runtime();
    if (rt) {
        dq_runtime_dispatch_fault(rt, target_pc);
    }
}

/* Direct linking is disabled in the bridge: each slot is re-resolved through
 * the literal dispatcher, which the reference documents as the always-safe
 * `NDS_DIRECT_LINK=0` behaviour. The slot is left exactly as generated
 * code left it (pure cache), and `slot->fn` is never called unvalidated. */
void runtime_link_call(abi_link_slot *slot) {
    if (slot) {
        abi_dispatch(slot->target_pc);
    }
}

void runtime_link_branch(abi_link_slot *slot) {
    if (slot) {
        abi_dispatch(slot->target_pc);
    }
}

void runtime_link_fallthrough(abi_link_slot *slot) {
    if (slot) {
        abi_dispatch(slot->target_pc);
    }
}

/* ── Call/return stack ───────────────────────────────────────────── */

void runtime_call_push_return(uint32_t return_pc) {
    dq_runtime *rt = abi_runtime();
    if (rt) {
        dq_runtime_call_push(rt, return_pc);
    }
}

int runtime_call_should_return(uint32_t target_pc) {
    dq_runtime *rt = abi_runtime();
    return rt && dq_runtime_call_should_return(rt, target_pc) ? 1 : 0;
}

void runtime_call_cancel_return(uint32_t return_pc) {
    dq_runtime *rt = abi_runtime();
    if (rt) {
        dq_runtime_call_cancel(rt, return_pc);
    }
}

/* ── Yielding ────────────────────────────────────────────────────── */

bool runtime_should_yield_slow(void) {
    dq_runtime *rt = abi_runtime();
    if (!rt) {
        return true;
    }
    rt->insns = (uint32_t)g_insn_count[abi_cpu_index()];
    return dq_runtime_should_yield(rt);
}

bool runtime_slice_yield(void) {
    dq_runtime *rt = abi_runtime();
    if (!rt) {
        return false;
    }
    /* Budget-driven only: the bridge runs one slice at a time and has no
     * scheduler preemption, so nothing else may claim a yield. */
    rt->insns = (uint32_t)g_insn_count[abi_cpu_index()];
    return dq_runtime_should_yield(rt);
}

void runtime_insn_slow(void) {
    g_insn_count[abi_cpu_index()]++;
}

void runtime_tick_slow(uint32_t cycles) {
    g_runtime_cycles += cycles;
}

/* ── Inert notes ─────────────────────────────────────────────────── */

void runtime_note_code_write_pages(const uint32_t *pages, uint32_t count) {
    (void)pages;
    (void)count;
}

void runtime_note_live_write(uint32_t addr, uint32_t width, uint32_t old_value,
                            uint32_t new_value) {
    (void)addr;
    (void)width;
    (void)old_value;
    (void)new_value;
}

void runtime_trace_event_slow(uint32_t kind, uint32_t pc, uint32_t addr,
                             uint32_t value, uint32_t width) {
    (void)kind;
    (void)pc;
    (void)addr;
    (void)value;
    (void)width;
}

#endif /* !DQ_SMOKE_BANK */
