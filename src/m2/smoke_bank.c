/* Generated-code ABI glue for the M2 target smoke test.
 *
 * The bank is ndsrecomp output compiled for ARM11 (ARMv6K/VFPv2). Generated
 * bodies are `void fn(void)`, read and write the global `ArmCpuState g_cpu`,
 * and call runtime helpers. This file supplies exactly the symbols
 * `arm-none-eabi-nm -u` reports undefined for the emitted bank, minus:
 *
 *   - `g_cpu`, defined once by src/core/game_runtime.c (CTR-044), so the bank,
 *     the bridge and the application share one CPU object;
 *   - `arm_set_nzc_logic` and `arm_set_nzcv_sub`, implemented by the bridge.
 *
 * `runtime_swi` is the BIOS service boundary. The emitter turns a guest `swi`
 * into `runtime_swi(imm); return;`, so a handled service resumes the same
 * entry at R15 (the instruction after the SWI, which hardware would execute
 * next), and an unmodelled one records DQ_RUNTIME_FAULT_UNIMPLEMENTED at the
 * SWI rather than inventing a result.
 *
 * Everything here runs on the application's real guest bus and CPU storage.
 * There is no interpreter fallback: a dispatch miss is a recorded fault that
 * stops the run, and a failed bus access is recorded at the failing address
 * rather than returning a fabricated value as if it had succeeded.
 *
 * This translation unit is compiled only in a `SMOKE_BANK=` build; it includes
 * reference headers, so it must never enter the shipping source list.
 */
#include "runtime_arm.h"

#include "arm9_block.h"

#include "dqix3ds/game_runtime.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_bios.h"
#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/memory.h"
#include "dqix3ds/smoke.h"

#include <string.h>

/* Synthetic fixture, all inside the 4 MiB window. The same values are used by
 * the host twin, so the two digests are comparable. */
#define SMOKE_LIST 0x02100000u
#define SMOKE_RECORDS 0x02100100u
#define SMOKE_RECORD_COUNT 4u
#define SMOKE_RECORD_SIZE 24u
#define SMOKE_STACK 0x022FFF00u
/* CTR-016 start function: 46 instructions, reads the synthetic list and
 * records and returns through LR. It needs no ARM9 image bytes. */
#define SMOKE_ENTRY 0x0208D9E8u
#define SMOKE_BUDGET 200000u

extern const NdsDispatchEntry g_dispatch_arm9_block[];
extern const unsigned g_dispatch_arm9_block_len;
/* The ITCM bank is emitted only with `--itcm`. Weak, so a one-bank build still
 * links; registration is automatic when the table is present (CTR-201). */
extern const NdsDispatchEntry g_dispatch_arm9_itcm[] __attribute__((weak));
extern const unsigned g_dispatch_arm9_itcm_len __attribute__((weak));

/* ── generated-code globals ─────────────────────────────────────────────
 * The exact set from `arm-none-eabi-nm -u` on the emitted bank object. The
 * fast-window descriptors keep NULL data so no harness fast path is implied;
 * g_runtime_deep_trace forces the slow bus helpers the bridge implements. */
NdsCpu g_nds_active = NDS_ARM9;
uint64_t g_insn_count[2];
uint32_t g_insn_hook_armed = 0;
uint32_t g_runtime_deep_trace = 1;
unsigned long long g_runtime_cycles = 0;
unsigned long long g_nds_fast_limit = 0;
unsigned char g_nds_unwinding = 0;
uint32_t g_last_data_addr[2];
uint32_t g_last_code_pc[2];
uint32_t g_memt_itcm_limit = 0;
uint32_t g_memt_dtcm_base = 0;
uint32_t g_memt_dtcm_size = 0;
uint8_t g_cp15_dcache_page[1u << 17];
uint8_t g_cp15_icache_page[1u << 17];
uint32_t g_cp15_class_ready = 0;
uint32_t g_cp15_timing_generation = 1;
uint32_t g_arm9_code_pub_gen = 1;
uint32_t g_arm9_code_class_shift = 0;
uint32_t g_arm9_itcm_code_limit = 0;
uint32_t g_runtime_live_transfer_trace = 0;
NdsBusFastWin g_busf_main;
NdsBusFastWin g_busf_wram_lo[2];
NdsBusFastWin g_busf_wram_hi[2];
NdsBusFastWin g_busf_itcm;
NdsBusFastWin g_busf_dtcm;
uint32_t g_busf_itcm_limit = 0;
uint32_t g_busf_dtcm_base = 0;
uint32_t g_busf_dtcm_limit = 0;

static bool s_returned;
static bool s_ran;

static dq_runtime *rt(void) {
    return dq_game_runtime_state();
}

static dq_bus *bus(void) {
    return dq_game_runtime_bus();
}

static bool is_caller_return(uint32_t pc) {
    return (pc & ~1u) == (DQ_SMOKE_RETURN_PC & ~1u);
}

/* One bank's dispatch table. The lookup is shared: only the rows differ, so a
 * second bank costs a descriptor, not another scanner. */
typedef struct bank_rows {
    const NdsDispatchEntry *entries;
    unsigned count;
} bank_rows;

/* Resolves one target through a bank's emitted rows. A row with a validation
 * pointer is refused: there is no target-side validator yet, so it is never
 * trusted merely because it is present. */
static bool rows_lookup(void *context, uint32_t addr, unsigned thumb,
                        void (**out_fn)(void)) {
    const bank_rows *rows = (const bank_rows *)context;
    if (rows == NULL || rows->entries == NULL) {
        return false;
    }
    for (unsigned i = 0; i < rows->count; ++i) {
        const NdsDispatchEntry *entry = &rows->entries[i];
        if (entry->addr != addr || entry->thumb != thumb) {
            continue;
        }
        if (entry->validation != 0) {
            return false;
        }
        *out_fn = entry->fn;
        return true;
    }
    return false;
}

static bool rows_cover(const bank_rows *rows, uint32_t addr) {
    void (*fn)(void) = NULL;
    return rows_lookup((void *)rows, addr, 0u, &fn) && fn != NULL;
}

/* The registry stores the descriptor's address (`rt->banks[i] = bank`), not a
 * copy, so a bank declared on the stack leaves a dangling entry behind: the
 * smoke run registered one that way and the frame loop would have read freed
 * stack. Static descriptors and static row tables, filled at registration. */
static bank_rows s_arm9_rows;
static bank_rows s_itcm_rows;
static dq_generated_bank s_arm9_bank;
static dq_generated_bank s_itcm_bank;

bool dq_smoke_bank_register(void) {
    if (!dq_game_runtime_init()) {
        return false;
    }
    if (rt() == NULL) {
        return false;
    }
    dq_game_runtime_unregister_bank();

    s_arm9_rows.entries = g_dispatch_arm9_block;
    s_arm9_rows.count = g_dispatch_arm9_block_len;
    s_arm9_bank.id = rows_cover(&s_arm9_rows, 0x02000800u) ? "arm9-reset"
                                                          : "ctr016-wide";
    s_arm9_bank.lookup = &rows_lookup;
    s_arm9_bank.context = &s_arm9_rows;
    s_arm9_bank.count = s_arm9_rows.count;
    if (!dq_game_runtime_register_bank(&s_arm9_bank)) {
        return false;
    }

    /* A bank emitted beside the ARM9 one is registered here without a second
     * call site: the table's presence is the whole condition. */
    if (g_dispatch_arm9_itcm != NULL) {
        s_itcm_rows.entries = g_dispatch_arm9_itcm;
        s_itcm_rows.count = g_dispatch_arm9_itcm_len;
        s_itcm_bank.id = "itcm-reset";
        s_itcm_bank.lookup = &rows_lookup;
        s_itcm_bank.context = &s_itcm_rows;
        s_itcm_bank.count = s_itcm_rows.count;
        (void)dq_game_runtime_register_bank(&s_itcm_bank);
    }
    return true;
}

static void dispatch(uint32_t pc) {
    dq_runtime *r = rt();
    if (!r) {
        return;
    }
    if (is_caller_return(pc)) {
        /* Explicit stop: the guest returned to the caller marker. */
        s_returned = true;
        dq_runtime_request_stop(r);
        return;
    }
    dq_runtime_dispatch(r, pc, true);
}

/* ── generated-code ABI ─────────────────────────────────────────────── */
uint32_t bus_read_u32_slow(uint32_t addr) {
    uint32_t value = 0;
    dq_bus *b = bus();
    if (!b || !dq_bus_read32(b, addr, &value)) {
        dq_runtime *r = rt();
        if (r) {
            dq_runtime_bus_fault(r, addr, 32, false);
        }
        return 0;
    }
    return value;
}

uint16_t bus_read_u16_slow(uint32_t addr) {
    uint16_t value = 0;
    dq_bus *b = bus();
    if (!b || !dq_bus_read16(b, addr, &value)) {
        dq_runtime *r = rt();
        if (r) {
            dq_runtime_bus_fault(r, addr, 16, false);
        }
        return 0;
    }
    return value;
}

uint8_t bus_read_u8_slow(uint32_t addr) {
    uint8_t value = 0;
    dq_bus *b = bus();
    if (!b || !dq_bus_read8(b, addr, &value)) {
        dq_runtime *r = rt();
        if (r) {
            dq_runtime_bus_fault(r, addr, 8, false);
        }
        return 0;
    }
    return value;
}

void bus_write_u32_slow(uint32_t addr, uint32_t value) {
    dq_bus *b = bus();
    if (!b || !dq_bus_write32(b, addr, value)) {
        dq_runtime *r = rt();
        if (r) {
            dq_runtime_bus_fault(r, addr, 32, true);
        }
    }
}

void bus_write_u16_slow(uint32_t addr, uint16_t value) {
    dq_bus *b = bus();
    if (!b || !dq_bus_write16(b, addr, value)) {
        dq_runtime *r = rt();
        if (r) {
            dq_runtime_bus_fault(r, addr, 16, true);
        }
    }
}

void bus_write_u8_slow(uint32_t addr, uint8_t value) {
    dq_bus *b = bus();
    if (!b || !dq_bus_write8(b, addr, value)) {
        dq_runtime *r = rt();
        if (r) {
            dq_runtime_bus_fault(r, addr, 8, true);
        }
    }
}

/* CpuSet's memory, on the application's own guest bus. Widths 2 and 4 are the
 * ones the service uses; a refused access records the bus fault the same way
 * bus_read_*_slow does, rather than returning a plausible value. */
static uint32_t bios_mem_read(void *context, uint32_t address, unsigned width) {
    dq_bus *b = context;
    unsigned long value = 0;
    bool ok = false;
    if (width == 4u) {
        uint32_t word = 0;
        ok = b && dq_bus_read32(b, address, &word);
        value = word;
    } else if (width == 2u) {
        uint16_t half = 0;
        ok = b && dq_bus_read16(b, address, &half);
        value = half;
    } else if (width == 1u) {
        /* The LZ77 stream is read as bytes (guest_bios.h). */
        uint8_t byte = 0;
        ok = b && dq_bus_read8(b, address, &byte);
        value = byte;
    }
    if (!ok) {
        dq_runtime *r = rt();
        if (r) {
            dq_runtime_bus_fault(r, address, width, false);
        }
        return 0;
    }
    return (uint32_t)value;
}

static void bios_mem_write(void *context, uint32_t address, unsigned width,
                           uint32_t value) {
    dq_bus *b = context;
    bool ok;
    if (width == 4u) {
        ok = b && dq_bus_write32(b, address, value);
    } else if (width == 2u) {
        ok = b && dq_bus_write16(b, address, (uint16_t)value);
    } else if (width == 1u) {
        /* LZ77UnCompWram writes bytes (guest_bios.h). */
        ok = b && dq_bus_write8(b, address, (uint8_t)value);
    } else {
        ok = false;
    }
    if (!ok) {
        dq_runtime *r = rt();
        if (r) {
            dq_runtime_bus_fault(r, address, width, true);
        }
    }
}

/* A BIOS SWI from generated code. The emitter already set R15 to the next
 * instruction; a handled service resumes that entry (with CPSR.T after the
 * exchange rule, exactly as the host twin does), and an unmodelled one stays a
 * named gap at the SWI's own address. */
void runtime_swi(uint32_t swi_imm) {
    const uint32_t thumb = (g_cpu.cpsr & DQ_CPSR_T_BIT) ? 1u : 0u;
    /* SWI 5 IntrWait(discard, flags): the BIOS halt, not a service that
     * returns. It records the request and the resume address; the step loop
     * advances time and resumes when a matching bit arrives (CTR-277). */
    if (swi_imm == 5u) {
        dq_runtime *r = rt();
        if (r) {
            dq_runtime_begin_wait(r, g_cpu.R[1], g_cpu.R[0], g_cpu.R[15] & ~1u);
        }
        return;
    }
    dq_bios_mem mem;
    mem.context = bus();
    mem.read = bios_mem_read;
    mem.write = bios_mem_write;
    if (dq_bios_swi(swi_imm, g_cpu.R, &mem)) {
        const uint32_t next = g_cpu.R[15] & ~1u;
        dispatch(next | thumb);
        return;
    }
    dq_runtime *r = rt();
    if (r) {
        const uint32_t width = thumb ? 2u : 4u;
        dq_runtime_note_unimplemented(r, (g_cpu.R[15] & ~1u) - width);
    }
}

void runtime_dispatch(uint32_t pc) {
    dispatch(pc);
}

void runtime_dispatch_with_exchange(uint32_t pc) {
    dispatch(pc);
}

void runtime_dispatch_bad_entry(uint32_t pc) {
    dq_runtime *r = rt();
    if (r) {
        dq_runtime_dispatch_fault(r, pc);
    }
}

void runtime_dispatch_miss(uint32_t pc) {
    dq_runtime *r = rt();
    if (r) {
        dq_runtime_dispatch_fault(r, pc);
    }
}

void runtime_link_call(NdsLinkSlot *slot) {
    if (slot) {
        dispatch(slot->target_pc);
    }
}

void runtime_link_branch(NdsLinkSlot *slot) {
    if (slot) {
        dispatch(slot->target_pc);
    }
}

void runtime_link_fallthrough(NdsLinkSlot *slot) {
    if (slot) {
        dispatch(slot->target_pc);
    }
}

void runtime_call_push_return(uint32_t return_pc) {
    dq_runtime *r = rt();
    if (r) {
        dq_runtime_call_push(r, return_pc);
    }
}

int runtime_call_should_return(uint32_t target_pc) {
    dq_runtime *r = rt();
    return r && dq_runtime_call_should_return(r, target_pc) ? 1 : 0;
}

void runtime_call_cancel_return(uint32_t return_pc) {
    dq_runtime *r = rt();
    if (r) {
        dq_runtime_call_cancel(r, return_pc);
    }
}

bool runtime_should_yield_slow(void) {
    dq_runtime *r = rt();
    if (!r) {
        return true;
    }
    /* The generated code increments its own counter; the bridge budget reads
     * this field. */
    r->insns = (uint32_t)g_insn_count[0];
    return dq_runtime_should_yield(r);
}

bool runtime_slice_yield(void) {
    return false;
}

void runtime_insn_slow(void) {}

void runtime_tick_slow(uint32_t cycles) {
    g_runtime_cycles += cycles;
}

void runtime_note_code_write_pages(const uint32_t *pages, uint32_t count) {
    (void)pages;
    (void)count;
}

void runtime_note_live_write(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    (void)a;
    (void)b;
    (void)c;
    (void)d;
}

void runtime_trace_event_slow(uint32_t kind, uint32_t pc, uint32_t addr,
                              uint32_t value, uint32_t width) {
    (void)kind;
    (void)pc;
    (void)addr;
    (void)value;
    (void)width;
}

/* Deterministic counters, not a DS timing model: nothing in this run claims
 * cycle accuracy. */
uint32_t runtime_mem_cycles_slow(uint32_t addr, uint32_t width, uint32_t write) {
    (void)addr;
    (void)width;
    (void)write;
    return 1;
}

uint32_t runtime_mul_cycles(uint32_t a, uint32_t b, uint32_t c) {
    (void)a;
    (void)b;
    (void)c;
    return 1;
}

uint32_t runtime_code_cycles(uint32_t addr) {
    (void)addr;
    return 1;
}

uint32_t arm9_refill_cycles(uint32_t addr) {
    (void)addr;
    return 3;
}

uint32_t arm7_refill_cycles(uint32_t addr) {
    (void)addr;
    return 3;
}

uint32_t arm7_cycle_combine(uint32_t flat, uint32_t num_d, uint32_t num_i,
                            uint32_t write) {
    (void)num_i;
    (void)write;
    return flat + num_d;
}

/* ── fixture and run ────────────────────────────────────────────────── */

static void build_fixture(void) {
    dq_bus *b = bus();
    if (!b) {
        return;
    }
    (void)dq_bus_write32(b, SMOKE_LIST, SMOKE_RECORDS);
    (void)dq_bus_write16(b, SMOKE_LIST + 4u, (uint16_t)SMOKE_RECORD_COUNT);
    for (uint32_t i = 0; i < SMOKE_RECORD_COUNT; ++i) {
        const uint32_t record = SMOKE_RECORDS + i * SMOKE_RECORD_SIZE;
        (void)dq_bus_write16(b, record, (uint16_t)(i + 1u));
        (void)dq_bus_write32(b, record + 4u, 0x10u * (i + 1u));
    }
}

/* FNV-1a over every 16th 32-bit word of the 4 MiB window. Sampling keeps the
 * cost small on ARM11 while still covering the whole address range. */
static uint32_t ram_hash(void) {
    dq_bus *b = bus();
    uint32_t hash = 2166136261u;
    if (!b) {
        return 0;
    }
    for (uint32_t addr = DQ_GAME_RAM_BASE;
         addr < DQ_GAME_RAM_BASE + DQ_GAME_RAM_SIZE; addr += 64u) {
        uint32_t word = 0;
        if (!dq_bus_read32(b, addr, &word)) {
            word = 0xFFFFFFFFu;
        }
        hash ^= word;
        hash *= 16777619u;
    }
    return hash;
}

static const char *classify(dq_runtime *r) {
    if (s_returned) {
        return "returned";
    }
    if (!r) {
        return "no-runtime";
    }
    switch (r->fault) {
        case DQ_RUNTIME_FAULT_NONE:
            return "ran";
        case DQ_RUNTIME_FAULT_BUS:
            return "fault-bus";
        case DQ_RUNTIME_FAULT_DISPATCH:
            return "fault-dispatch";
        case DQ_RUNTIME_FAULT_RETURN_STACK:
            return "fault-stack";
        case DQ_RUNTIME_FAULT_STOP:
            return r->insns >= r->insn_budget ? "budget" : "stopped";
        case DQ_RUNTIME_FAULT_UNIMPLEMENTED:
        default:
            return "fault-other";
    }
}

bool dq_smoke_bank_run(dq_smoke_result *out) {
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof *out);
    if (s_ran) {
        out->state = "already-run";
        return false;
    }
    if (!dq_smoke_bank_register()) {
        out->state = "register-failed";
        return false;
    }
    dq_runtime *r = rt();

    /* Guest reset contract (Supervisor/ARM, IRQ/FIQ disabled), then the
     * fixture and the caller-supplied state. */
    if (!dq_game_runtime_reset()) {
        out->state = "reset-failed";
        return false;
    }
    build_fixture();

    dq_guest_cpu *cpu = dq_game_runtime_cpu();
    cpu->r[0] = SMOKE_LIST;
    cpu->r[1] = 3u;
    cpu->r[13] = SMOKE_STACK;
    cpu->r[14] = DQ_SMOKE_RETURN_PC;
    cpu->r[15] = SMOKE_ENTRY;

    s_returned = false;
    s_ran = true;
    dq_runtime_set_instruction_budget(r, SMOKE_BUDGET);
    (void)dq_game_runtime_enter(SMOKE_ENTRY);

    out->state = classify(r);
    out->entry = SMOKE_ENTRY;
    out->budget = SMOKE_BUDGET;
    out->insns = (uint32_t)g_insn_count[0];
    out->dispatches = r->dispatches;
    out->pushes = r->pushes;
    out->returns = r->returns;
    out->misses = r->misses;
    out->fault = (uint32_t)r->fault;
    out->fault_pc = r->fault_pc;
    out->fault_addr = r->fault_addr;
    out->r0 = cpu->r[0];
    out->r1 = cpu->r[1];
    out->r2 = cpu->r[2];
    out->r3 = cpu->r[3];
    out->r13 = cpu->r[13];
    out->r14 = cpu->r[14];
    out->r15 = cpu->r[15];
    out->cpsr = cpu->cpsr;
    out->mem_hash = ram_hash();
    return true;
}
