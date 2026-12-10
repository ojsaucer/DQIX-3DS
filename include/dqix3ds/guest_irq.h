/* Guest scheduling, timers and interrupt delivery (corrections #3 and #4).
 *
 * WHAT THIS IS
 *
 * A libctru-free model of the pieces the guest needs before it can be
 * interrupted at all. docs/re/M2_IRQ_AUDIT.md (CTR-166) found the delivery
 * layer absent: no exception entry (G1), no interrupt source (G2), and the
 * CPSR I/F bits stored but never consulted (G3). Today TIMER0 stores its
 * reload and control without ticking, and IF reads pin-zero because nothing
 * can set a bit.
 *
 * This module supplies the missing source side and the delivery decision:
 *
 *   - four incrementing 16-bit timers with reload, prescaler and IRQ-on-
 *     overflow (control bits 0-1 prescaler, 6 IRQ enable, 7 start; GBATEK,
 *     "GBA Timers", https://problemkaputt.de/gbatek-gba-timers.htm);
 *   - IE / IF / IME with the documented gating, where a write of 1 to IF
 *     acknowledges (clears) that bit and a read returns the pending flags
 *     (GBATEK, "DS Interrupts",
 *     https://www.problemkaputt.de/gbatek-ds-interrupts.htm);
 *   - one deterministic step the runtime calls per fixed step, returning
 *     whether a delivery is due and which source it is.
 *
 * WHAT THIS IS NOT
 *
 * It does not enter the exception. The vector, SPSR save, mode switch and
 * LR_irq are G1's job and stay out of this slice; the contract they need is
 * stated here as constants so the entry code and the model cannot disagree:
 * IRQ vector 0x00000018, CPSR mode 0x12 with I set, return address = the
 * instruction after the interrupted one plus 4 (ARM9).
 *
 * Deliberately deferred, named rather than approximated:
 *
 *   - cascade (control bit 2): timer N+1 counting on timer N's overflow. A
 *     cascaded timer does not advance from elapsed cycles in this model; it
 *     is skipped, so a game that chains timers is not silently mis-timed.
 *   - prescaler phase across a stop/start: the phase resets on a 0->1 start
 *     edge, matching the counter reload. Sub-tick phase while stopped is not
 *     accumulated.
 *   - timer IRQ delay, VBlank/HBlank/VCOUNT-match, keypad, IPC and DMA
 *     sources: the IF bit assignment is modelled (bit 3-6 for timers), the
 *     sources are not.
 *   - the DS BIOS IRQ trampoline (handler pointer at DTCM+3FFC). The runtime
 *     decides the handler; this module only reports the source.
 *
 * The runtime's delivery order is the lowest set bit first. That is a
 * deterministic choice, not a claim of documented hardware priority: GBATEK
 * assigns the bits but does not state a priority rule, so none is invented
 * here.
 *
 * No hardware evidence is implied. The host suite exercises this module.
 */
#ifndef DQIX3DS_GUEST_IRQ_H
#define DQIX3DS_GUEST_IRQ_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/guest_cpu.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_GUEST_TIMER_COUNT 4u

/* IRQ vector and entry CPSR (mode 0x12, I set, T clear). G1 consumes these;
 * they are here so the model and the entry code share one definition. */
#define DQ_GUEST_IRQ_VECTOR 0x00000018u
#define DQ_GUEST_IRQ_ENTRY_CPSR 0x00000092u

/* Where the guest installs its IRQ entry. Evidence, CTR-380: the ARM9 image
 * stores the address of its own dispatcher there at 0x020C8A88 --
 *     ldr r2,=0x020C8AAC ; str r2,[r0,#0xFDC] with r0 = 0x027E3000
 * -- so the word is 0x027E3FDC, reached from 0x020C8A3C <- 0x020C84xx init-all.
 * A full disassembly of arm9.bin, the ITCM image, arm7.bin and bios7/bios9
 * contains no reference to 0x027E3FFC, which the earlier record claimed. The
 * old word is kept only as a printed diagnostic; nothing writes it.
 *
 * Open: the ITCM IRQ dispatcher at 0x01FF8000 takes the handler from a *table*
 * at 0x027E0000 indexed by the IRQ bit (`ldr r0,[r1,r0,lsl#2]`), not from this
 * word. What fills that table is not established yet. */
#define DQ_GUEST_IRQ_HANDLER_PTR 0x027E3FDCu
/* The word the record used before CTR-380. No writer in any image we hold. */
#define DQ_GUEST_IRQ_HANDLER_PTR_LEGACY 0x027E3FFCu

/* IE/IF bit assignment (GBATEK, "DS Interrupts"). Only the timer bits are
 * raised by this module today. */
#define DQ_GUEST_IF_VBLANK (1u << 0)
#define DQ_GUEST_IF_TIMER0 (1u << 3)
#define DQ_GUEST_IF_TIMER1 (1u << 4)
#define DQ_GUEST_IF_TIMER2 (1u << 5)
#define DQ_GUEST_IF_TIMER3 (1u << 6)
/* FIFO receive not empty: the ARM9's own SDK defines it as bit 18
 * (NitroSDK/Interrupts.h: IRQ_MASK_FIFO_RECEIVE_NOT_EMPTY (1 << 18)), and the
 * reset path's IE at the stop is exactly this bit. */
#define DQ_GUEST_IF_IPC_RECEIVE (1u << 18)
/* NDS-Slot Game Card Data Transfer Completion: GBATEK "DS Interrupts" lists bit
 * 19 as that, and libnds names the same mask IRQ_CARD = BIT(19)
 * (nds/interrupts.h). The two measured savestates both sit with this bit
 * pending in IF and not enabled in IE, which is why delivery is refused as
 * masked rather than raised. */
#define DQ_GUEST_IF_CARD_COMPLETE (1u << 19)

/* Timer control bits (GBATEK, "GBA Timers"). */
#define DQ_TIMER_PRESCALE_MASK 0x0003u
#define DQ_TIMER_CASCADE 0x0004u
#define DQ_TIMER_IRQ 0x0040u
#define DQ_TIMER_START 0x0080u

typedef struct dq_guest_timer {
    uint16_t reload;  /* copied into the counter on a start edge or overflow */
    uint16_t counter; /* the value a read returns */
    uint16_t control; /* prescaler, cascade, IRQ enable, start */
    uint64_t phase;   /* prescaler accumulator, in guest cycles */
} dq_guest_timer;

typedef struct dq_guest_irq {
    dq_guest_timer timers[DQ_GUEST_TIMER_COUNT];
    uint32_t ie;     /* enabled mask */
    uint32_t iflags; /* pending request bits */
    uint32_t ime;    /* bit 0 gates IE/IF */

    /* Diagnostics, never read by the model. */
    uint32_t overflows; /* timer wraps since init */
} dq_guest_irq;

/* One deterministic step. `pending` is the gated request mask
 * (IME ? IE & IF : 0); `source` is its lowest bit, or 0; `deliverable` is
 * pending != 0 with CPSR.I clear. */
typedef struct dq_guest_irq_step_info {
    uint32_t pending;
    uint32_t source;
    bool deliverable;
} dq_guest_irq_step_info;

void dq_guest_irq_init(dq_guest_irq *irq);

/* Timer register file. Index is 0..DQ_GUEST_TIMER_COUNT-1; anything else is
 * ignored. A 0->1 start edge copies `reload` into the counter and resets the
 * prescaler phase, as GBATEK documents. Writing `reload` does not change the
 * current counter. */
void dq_guest_timer_set_reload(dq_guest_irq *irq, unsigned index,
                               uint16_t reload);

/* Writing the counter register copies the value into BOTH the reload and the
 * counter (GBATEK, "GBA Timers": the written value is the new reload and the
 * timer restarts from it). Initialize64BitTimer writes 0 to the counter and
 * then starts the timer expecting the first tick to run from that value. */
void dq_guest_timer_write_counter(dq_guest_irq *irq, unsigned index,
                                  uint16_t value);
void dq_guest_timer_set_control(dq_guest_irq *irq, unsigned index,
                                uint16_t control);
uint16_t dq_guest_timer_counter(const dq_guest_irq *irq, unsigned index);

/* IE / IF / IME. `dq_guest_irq_read_if` returns the pending bits. A write to
 * IF acknowledges: each 1 clears that bit and each 0 leaves it (GBATEK). */
void dq_guest_irq_write_ie(dq_guest_irq *irq, uint32_t mask);
void dq_guest_irq_write_ime(dq_guest_irq *irq, uint32_t value);
uint32_t dq_guest_irq_read_if(const dq_guest_irq *irq);
void dq_guest_irq_acknowledge(dq_guest_irq *irq, uint32_t mask);

/* Raises request bits (latched in IF). The device model that owns the source
 * calls this; IE/IME still gate delivery, so raising a bit never delivers. */
void dq_guest_irq_raise(dq_guest_irq *irq, uint32_t bits);

/* Advances every started, non-cascaded timer by `guest_cycles` and raises the
 * timer's IF bit once per overflow when control bit 6 is set. Order is timer
 * index ascending, so a step is reproducible. */
void dq_guest_irq_advance(dq_guest_irq *irq, uint32_t guest_cycles);

/* Gated request mask, lowest pending source, and the full step decision. */
uint32_t dq_guest_irq_pending(const dq_guest_irq *irq);
uint32_t dq_guest_irq_next(const dq_guest_irq *irq);

/* The one delivery rule both the host comparison and the CTR runtime use: a
 * pending request (IME & IE & IF) is deliverable only when the CPU is not
 * masking interrupts and is not already in IRQ mode. Writing it once keeps the
 * two halves from disagreeing about *when* an exception may be taken, which is
 * exactly what made the earlier `--irq-entry` gate fail for a non-interrupt
 * reason. */
bool dq_guest_irq_deliverable(const dq_guest_irq *irq, uint32_t cpsr);

/* Where the guest's crt0 reads the base it builds its stacks from: the word at
 * 0x02000930 holds the DTCM base (0x027E0000 in the USA image). */
#define DQ_GUEST_IRQ_STACK_CONST_PTR 0x02000930u

/* The IRQ-mode SP the guest's own crt0 computes, from that base word.
 *
 * 0x02000830-0x02000850 is `msr cpsr_c,#0x12` (SVC->IRQ), `ldr r0,[0x02000930]`,
 * `add r0,#0x3FC0`, `sub r0,#0x40`, `sub sp,r0,#4`, then a bit-2 alignment
 * step. With the USA image's base the result is 0x027E3F7C, whose bit 2 is set,
 * so the align branch is not taken. Returns 0 for a zero base, which lets the
 * caller keep the `no-irq-stack` refusal instead of entering with a bad bank.
 *
 * This is the guest's arithmetic, not a chosen value: the firmware supplies
 * SP_irq before the entry point, and the reset path reaches its first interrupt
 * (WaitByLoop, 0x02000466) before this block runs (CTR-210/211). */
uint32_t dq_guest_irq_stack_from_constants(uint32_t dtcm_base);
dq_guest_irq_step_info dq_guest_irq_step(dq_guest_irq *irq,
                                        uint32_t guest_cycles, bool cpsr_i);

/* Exception entry (M2_IRQ_AUDIT G1). `handler` is what the caller read from
 * DQ_GUEST_IRQ_HANDLER_PTR; the decision order is the documented one: the
 * CPU's I bit, then IME, then IE & IF, then a handler must exist.
 *
 * On DQ_GUEST_IRQ_ENTERED the state is exactly what the hardware builds before
 * the handler runs: SPSR_irq = the interrupted CPSR, LR_irq = the address of
 * the instruction after the interrupted one plus 4 (ARM9), CPSR mode 0x12 with
 * I set and T clear, PC = handler. The active bank is saved by the mode switch,
 * and IF is NOT acknowledged here: the dispatcher writes IF, as the game's
 * code does.
 *
 * Nothing else is modelled: no vector fetch through 0x00000018 (the caller
 * decides where the trampoline lands), no FIQ bank, no timing. */
typedef enum dq_guest_irq_entry_result {
    DQ_GUEST_IRQ_ENTERED = 0,
    DQ_GUEST_IRQ_MASKED_CPSR_I,      /* CPSR I set: the CPU masks it */
    DQ_GUEST_IRQ_MASKED_IME,         /* IME bit 0 clear */
    DQ_GUEST_IRQ_MASKED_IE,          /* IE & IF has no bit */
    DQ_GUEST_IRQ_REFUSED_NO_HANDLER, /* handler address is 0: no trampoline */
    /* The IRQ bank's SP is still 0, so the handler's first push would write at
     * 0xFFFFFFFC (CTR-210). On hardware the BIOS IRQ entry pushes to SP_irq
     * before it jumps to the guest's trampoline, so this stack is supplied by
     * the firmware, not by the guest on this path; the port refuses rather than
     * guess a value. */
    DQ_GUEST_IRQ_REFUSED_NO_STACK,
    DQ_GUEST_IRQ_REFUSED_STATE       /* NULL irq, or invalid CPU state */
} dq_guest_irq_entry_result;

const char *dq_guest_irq_entry_name(dq_guest_irq_entry_result result);

dq_guest_irq_entry_result dq_guest_irq_enter(dq_guest_irq *irq,
                                             dq_guest_cpu *cpu,
                                             uint32_t interrupted_pc,
                                             uint32_t handler);

/* Exception return: the half the BIOS owns and this model did not run (CTR-215).
 *
 * On hardware the guest's trampoline returns into the BIOS stub, which restores
 * CPSR from SPSR_irq (mode, I, T and the flags) and the interrupted bank's
 * R13/R14, then resumes at LR_irq. Entry here stores LR_irq = interrupted + 4
 * and SPSR_irq = the interrupted CPSR, so "the guest reached LR_irq while still
 * in IRQ mode" is exactly the moment that stub is due. Leaving it out was not a
 * cosmetic gap: the interrupted function then ran in IRQ mode on the IRQ bank's
 * SP, and its own `pop {r3,pc}` popped from the wrong stack and jumped to 0
 * (measured on the reset path at 0x020CAF14).
 *
 * DQ_GUEST_IRQ_LEFT means the state is now the interrupted one: CPSR is exactly
 * SPSR_irq, R13/R14 are the interrupted bank's, and R15 is LR_irq (the
 * instruction after the interrupted one). Otherwise nothing is written. */
typedef enum dq_guest_irq_leave_result {
    DQ_GUEST_IRQ_LEFT = 0,
    DQ_GUEST_IRQ_LEAVE_NOT_DUE, /* not in IRQ mode, or R15 != LR_irq */
    DQ_GUEST_IRQ_LEAVE_REFUSED_STATE
} dq_guest_irq_leave_result;

const char *dq_guest_irq_leave_name(dq_guest_irq_leave_result result);

dq_guest_irq_leave_result dq_guest_irq_leave(dq_guest_cpu *cpu);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_GUEST_IRQ_H */
