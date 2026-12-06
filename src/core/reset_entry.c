/* Reset-entry fallback: the one entry no generated bank contains.
 *
 * This module is separate from the bridge (`generated_runtime.c`) and from the
 * game runtime's storage (`game_runtime.c`) on purpose: a build that links a
 * generated bank and the bridge must stay free of interpreter symbols
 * (`tools/ctr016/check_bridge_link.sh` checks that), so a caller links this
 * file only when it wants the fallback. The interpreter stays default-off
 * (`dq_interp_default_enabled()` is false): nothing here runs unless a caller
 * asks for one bounded run.
 */
#include "dqix3ds/game_runtime.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_interp.h"

#include "runtime_internal.h"

static bool bank_covers(const dq_generated_bank *bank, uint32_t addr,
                         unsigned thumb) {
    if (!bank || !bank->lookup) {
        return false;
    }
    void (*fn)(void) = NULL;
    return bank->lookup(bank->context, addr, thumb, &fn) && fn != NULL;
}

static bool runtime_covers(const dq_runtime *rt, uint32_t addr,
                            unsigned thumb) {
    for (unsigned i = 0; i < rt->bank_count; ++i) {
        if (bank_covers(rt->banks[i], addr, thumb)) {
            return true;
        }
    }
    return false;
}

bool dq_runtime_enter_interpreted(dq_runtime *rt, dq_interp *interp,
                                  uint32_t pc, uint32_t budget) {
    /* A bank is not a precondition: this is the fallback for a body no bank
     * covers, and the console proved the difference (2026-12-05): with no
     * bank registered the guard returned before interpreting, leaving
     * `fault=none`/`executed=0` instead of the entry's stop. */
    if (!rt || !rt->cpu || !interp || interp->cpu != rt->cpu ||
        interp->bus != rt->bus) {
        return false;
    }
    if (budget == 0u) {
        return false;
    }
    if ((pc & 1u) != 0u) {
        rt->fault_detail = "thumb";
        dq_bridge_record_fault(rt, DQ_RUNTIME_FAULT_UNIMPLEMENTED, pc);
        return false;
    }

    dq_bridge_set_active(rt);
    rt->stop_requested = false;
    rt->fault = DQ_RUNTIME_FAULT_NONE;
    rt->fault_pc = 0u;
    rt->fault_addr = 0u;
    rt->fault_width = 0u;
    rt->fault_write = false;
    rt->fault_detail = NULL;
    rt->depth = 0u;
    rt->cpu->r[15] = pc;
    rt->cpu->cpsr &= ~DQ_CPSR_T_BIT;

    for (uint32_t i = 0; i < budget; ++i) {
        const uint32_t next = rt->cpu->r[15];
        if (next == interp->stop_pc) {
            rt->fault_detail = "stop";
            dq_bridge_record_fault(rt, DQ_RUNTIME_FAULT_STOP, next);
            return false;
        }
        /* Bank code is the interpreter's edge: hand control back to it
         * instead of interpreting an instruction the bank owns. */
        if (runtime_covers(rt, next, 0u)) {
            dq_runtime_dispatch(rt, next, false);
            return rt->fault == DQ_RUNTIME_FAULT_NONE &&
                   !rt->stop_requested;
        }
        const dq_interp_result result = dq_interp_step(interp);
        switch (result) {
        case DQ_INTERP_OK:
            continue;
        case DQ_INTERP_STOP:
            rt->fault_detail = "stop";
            dq_bridge_record_fault(rt, DQ_RUNTIME_FAULT_STOP, interp->stop_pc);
            return false;
        case DQ_INTERP_BUDGET:
            rt->fault_detail = "budget";
            dq_bridge_record_fault(rt, DQ_RUNTIME_FAULT_STOP, rt->cpu->r[15]);
            return false;
        case DQ_INTERP_FAULT_BUS:
            rt->fault_addr = interp->fault_addr;
            rt->fault_width = interp->fault_width;
            rt->fault_write = interp->fault_write;
            dq_bridge_record_fault(rt, DQ_RUNTIME_FAULT_BUS, interp->fault_pc);
            return false;
        case DQ_INTERP_FAULT_UNIMPLEMENTED:
        default:
            rt->fault_detail = interp->detail;
            dq_bridge_record_fault(rt, DQ_RUNTIME_FAULT_UNIMPLEMENTED,
                                    interp->fault_pc);
            return false;
        }
    }
    rt->fault_detail = "budget";
    dq_bridge_record_fault(rt, DQ_RUNTIME_FAULT_STOP, rt->cpu->r[15]);
    return false;
}

/* The game runtime's own interpreter, rebound for each interpreted run so
 * `executed` counts that run's instructions. Bound lazily: the generated path
 * never initializes the interpreter. `stop_pc` is left at an address this
 * runtime cannot map, so only a budget or a refusal ends a run (the caller
 * names a real stop PC through dq_runtime_enter_interpreted()). */
static dq_interp g_game_interp;
static bool g_game_interp_bound;

bool dq_game_runtime_enter_interpreted(uint32_t pc, uint32_t budget) {
    if (!dq_game_runtime_is_ready()) {
        return false;
    }
    if (!dq_interp_init(&g_game_interp, dq_game_runtime_cpu(),
                        dq_game_runtime_bus())) {
        return false;
    }
    g_game_interp.stop_pc = 0xFFFFFFFFu;
    g_game_interp_bound = true;
    return dq_runtime_enter_interpreted(dq_game_runtime_state(), &g_game_interp,
                                         pc, budget);
}

dq_interp *dq_game_runtime_interp(void) {
    return g_game_interp_bound ? &g_game_interp : NULL;
}
