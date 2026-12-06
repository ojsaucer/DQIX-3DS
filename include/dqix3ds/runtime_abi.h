/* The ndsrecomp runtime ABI, supplied by the CTR bridge (M2-101).
 *
 * A generated ndsrecomp bank is compiled against
 * `references/ndsrecomp/recompiler/armv4t/runtime_arm.h` and calls these
 * symbols by name. The bridge implements the same names so an emitted bank
 * links and runs without `src/m2/smoke_bank.c` (the test oracle).
 *
 * This header is ours: it mirrors the reference ABI's names, signatures and
 * struct layouts — an interface boundary, not copied code. Both are proven at
 * compile time for ARMv6K, by tools/ctr016/check_bridge_link.sh --bank:
 *   - `tools/ctr016/runtime_abi_probe.c` includes this header's types and
 *     the reference header together and asserts every size and field offset;
 *   - `src/core/runtime_abi.c` is also compiled with
 *     `DQ_RUNTIME_ABI_REFERENCE_SIGNATURES`, which has it include the
 *     reference header itself, so a wrong parameter type, a wrong return
 *     type or a wrong global type is a compiler error.
 *
 * Semantics in the bridge (documented, not borrowed):
 *   - dispatch resolves through the registered bank and records a fault on a
 *     miss; it never returns silently;
 *   - the call/return stack is the runtime's (`dq_runtime_call_*`);
 *   - a direct-link slot always takes the literal dispatch path (the
 *     reference's documented `NDS_DIRECT_LINK=0` behaviour, always correct),
 *     so the bridge writes no slot cache;
 *   - the cycle helpers are deterministic accounting counters (one unit per
 *     access), never a DS timing model and never a measured cycle count;
 *   - the ARM7 cycle-combine and refill helpers have no model and record
 *     `DQ_RUNTIME_FAULT_UNIMPLEMENTED`, which stops the slice by name;
 *   - the code-write/provenance notes are inert because the bridge resolves
 *     every dispatch afresh instead of caching generated bodies.
 */
#ifndef DQIX3DS_RUNTIME_ABI_H
#define DQIX3DS_RUNTIME_ABI_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/runtime_abi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The signature cross-check build includes the reference header, which
 * declares every global and function below: declaring them here too would
 * conflict on this side's struct identity, so it skips its own set. */
#if !defined(DQ_RUNTIME_ABI_REFERENCE_SIGNATURES)

/* ── Generated-code globals ────────────────────────────────────────────
 * The exact symbol set `arm-none-eabi-nm -u` reports for an emitted bank
 * (CTR-077). Types match `runtime_arm.h`. */
extern int g_nds_active; /* NdsCpu: 0 = ARM9, 1 = ARM7 */
extern uint64_t g_insn_count[2];
extern uint32_t g_insn_hook_armed;
extern uint32_t g_runtime_deep_trace;
extern unsigned long long g_runtime_cycles;
extern unsigned long long g_nds_fast_limit;
extern unsigned char g_nds_unwinding;
extern uint32_t g_last_data_addr[2];
extern uint32_t g_last_code_pc[2];
extern uint32_t g_memt_itcm_limit;
extern uint32_t g_memt_dtcm_base;
extern uint32_t g_memt_dtcm_size;
extern uint8_t g_cp15_dcache_page[1u << 17];
extern uint8_t g_cp15_icache_page[1u << 17];
extern uint32_t g_cp15_class_ready;
extern uint32_t g_cp15_timing_generation;
extern uint32_t g_arm9_code_pub_gen;
extern uint32_t g_arm9_code_class_shift;
extern uint32_t g_arm9_itcm_code_limit;
extern uint32_t g_runtime_live_transfer_trace;
extern dq_runtime_bus_fast_win g_busf_main;
extern dq_runtime_bus_fast_win g_busf_wram_lo[2];
extern dq_runtime_bus_fast_win g_busf_wram_hi[2];
extern dq_runtime_bus_fast_win g_busf_itcm;
extern dq_runtime_bus_fast_win g_busf_dtcm;
extern uint32_t g_busf_itcm_limit;
extern uint32_t g_busf_dtcm_base;
extern uint32_t g_busf_dtcm_limit;

/* ── Bus helpers ──────────────────────────────────────────────────────
 * Forwarded to the active runtime's real guest bus. A failed access records
 * `DQ_RUNTIME_FAULT_BUS` at the failing address instead of returning a
 * fabricated value as if it had succeeded; with no active runtime there is no
 * guest execution to serve, so reads return 0 and writes are ignored. */
uint8_t bus_read_u8_slow(uint32_t addr);
uint16_t bus_read_u16_slow(uint32_t addr);
uint32_t bus_read_u32_slow(uint32_t addr);
void bus_write_u8_slow(uint32_t addr, uint8_t value);
void bus_write_u16_slow(uint32_t addr, uint16_t value);
void bus_write_u32_slow(uint32_t addr, uint32_t value);

/* ── Cycle helpers ────────────────────────────────────────────────────
 * Deterministic accounting counters (one unit per access). They are not
 * derived from the DS memory-timing model and must never be reported as
 * cycle-accurate measurements. */
uint32_t runtime_mem_cycles_slow(uint32_t addr, uint32_t width,
                                uint32_t sequential);
uint32_t runtime_code_cycles(uint32_t addr);
uint32_t runtime_mul_cycles(uint32_t a, uint32_t b, uint32_t c);
uint32_t arm9_refill_cycles(uint32_t target);

/* No ARM7 timing model: records DQ_RUNTIME_FAULT_UNIMPLEMENTED (a named
 * gap that stops the slice) instead of inventing ARM7 clock units. */
uint32_t arm7_refill_cycles(uint32_t target);
uint32_t arm7_cycle_combine(uint32_t flat_cycles, uint32_t num_d,
                            uint32_t is_load, uint32_t has_internal);

/* ── Dispatch and the call/return stack ────────────────────────────── */
void runtime_dispatch(uint32_t target_pc);
void runtime_dispatch_with_exchange(uint32_t target_pc);
void runtime_dispatch_bad_entry(uint32_t target_pc);
void runtime_link_call(dq_runtime_link_slot *slot);
void runtime_link_branch(dq_runtime_link_slot *slot);
void runtime_link_fallthrough(dq_runtime_link_slot *slot);
void runtime_call_push_return(uint32_t return_pc);
int runtime_call_should_return(uint32_t target_pc);
void runtime_call_cancel_return(uint32_t return_pc);

/* Budget-driven yield: true when the active runtime's instruction budget is
 * exhausted. The bridge has no scheduler preemption, so nothing else yields. */
bool runtime_should_yield_slow(void);
bool runtime_slice_yield(void);
void runtime_insn_slow(void);
void runtime_tick_slow(uint32_t cycles);

/* Inert by design: the bridge re-resolves every dispatch, so there is no
 * provenance cache or trace ring to maintain. Documented no-ops, not "done". */
void runtime_note_code_write_pages(const uint32_t *pages, uint32_t count);
void runtime_note_live_write(uint32_t addr, uint32_t width, uint32_t old_value,
                            uint32_t new_value);
void runtime_trace_event_slow(uint32_t kind, uint32_t pc, uint32_t addr,
                             uint32_t value, uint32_t width);

#endif /* !DQ_RUNTIME_ABI_REFERENCE_SIGNATURES */

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_RUNTIME_ABI_H */
