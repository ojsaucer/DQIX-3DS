/* Target-side game runtime: the storage a generated ndsrecomp bank links
 * against, and nothing else.
 *
 * Generated bodies are `void fn(void)` and read/write a single global
 * `ArmCpuState g_cpu`; they never take a context pointer. This module therefore
 * defines exactly one object whose exported C symbol is `g_cpu`, byte-for-byte
 * the generated `ArmCpuState` layout (45 words / 180 bytes, see cpu_abi.h).
 * `dq_game_runtime_cpu()` returns that object, already bound through
 * `dq_cpu_bind()`, so the bank, the bridge and the application share one CPU
 * object with no copy and no synchronization boundary.
 *
 * Link rule: an image contains either this module's `g_cpu` or a driver's own
 * `ArmCpuState g_cpu` (as `tools/m2/replay.cpp` does), never both. Two
 * definitions are a duplicate-symbol error at link time by design; there is no
 * weak fallback that could silently pick the wrong storage.
 *
 * Owned state, all static and allocated at load time:
 *
 *   - `g_cpu`, the guest-visible CPU state;
 *   - one 4 MiB guest main-RAM array at guest base 0x02000000, wired to one
 *     `dq_bus`;
 *   - the main-RAM mirror the startup uses (0x02400000) as a RAM alias of
 *     that one array, so its uncached stacks at 0x027E3FC0 are the same bytes
 *     as 0x023E3FC0 and cannot diverge. The DS also mirrors at 0x02800000 and
 *     0x02C00000; neither has shown a need, so they are not mapped and an
 *     access there faults;
 *   - the two DS I/O registers the reset path touches (ds_mmio.h: VCOUNT and
 *     IME);
 *   - palette RAM at 0x05000000 and OAM at 0x07000000, each a 1 KiB store
 *     with its +0x400 mirror (ds_vram.h), which is what the startup's first
 *     two clears write;
 *   - one `dq_runtime` bound to `g_cpu` and that bus.
 *
 * Not modeled here: the other VRAM banks (0x06000000), TCM, overlay paging,
 * DMA, cache and access timing, or any display behaviour of a palette/OAM
 * write. Instruction decode and execution are M2 work outside this module.
 *
 * Exception entry: `dq_game_runtime_step` takes the ARM9 IRQ entry when the
 * delivery point reports an unmasked request, through `dq_guest_irq_enter` —
 * the same implementation the host harness uses (CTR-254). It builds the frame
 * the hardware would (SPSR_irq, IRQ mode, LR_irq, CPSR.I set) and lands on the
 * handler the guest installed at DTCM+0x3FFC, not on 0x18: no BIOS vector
 * executes in this port, so 0x18 could only ever be an unbanked stop. The
 * entry does not acknowledge the source; the handler does, with
 * `dq_game_runtime_irq_acknowledge`. The return is the guest's own
 * `SUBS PC, LR, #4`, modelled by `dq_guest_irq_leave`.
 * There is no dynamic allocation, no per-frame allocation, no file or ROM
 * access and no libctru dependency. Loading an image is the caller's explicit
 * step; this module never reads a ROM.
 */
#ifndef DQIX3DS_GAME_RUNTIME_H
#define DQIX3DS_GAME_RUNTIME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/ds_vram.h"
#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

/* DS main RAM window owned by this module. */
#define DQ_GAME_RAM_BASE 0x02000000u
#define DQ_GAME_RAM_SIZE 0x00400000u

/* Upper bound on the instructions one `dq_game_runtime_step` may retire. The
 * frame clock asks for a frame's worth of guest cycles, which can be over a
 * million instructions; running that in one slice took 200 ms of a 16.7 ms
 * frame on hardware (CTR-201). A capped step keeps presentation responsive.
 *
 * 4,096 was the first safe value and measured 2,043 us of guest work per
 * 16,750 us frame (0.499 us/instruction, CTR-202), leaving most of the frame
 * idle: the run held 600/600 steps with 0 dropped and a 16,753 us maximum, so
 * the cap, not the budget, was the limit. 16,384 is four times that work
 * (~8.2 ms at the measured rate), still inside the frame with ~8.5 ms left for
 * presentation; the next console report's max/p99/dropped decides whether it
 * holds or comes back down. */
#define DQ_GUEST_MAX_SLICE_INSNS 16384u

/* The one mirror this path needs: the startup's Supervisor stack at 0x027E3FC0
 * is the uncached view of 0x023E3FC0. The other two DS mirrors are not
 * modeled until a run needs them, so their absence is a fault, not a zero. */
#define DQ_GAME_RAM_MIRROR_0 0x02400000u
#define DQ_GAME_RAM_MIRROR_COUNT 1u
/* The 0x02400000 mirror is attached in two pieces: the ARM9 DTCM owns
 * 0x027E0000..0x027E3FFF, so the mirror skips that hole (CTR-254). */
#define DQ_GAME_RAM_MIRROR_ALIASES 2u

/* The ARM9 ITCM: a separate 32 KiB array, not a view of main RAM. Its decoded
 * bank entry is 0x01FF8000 (docs/architecture/M2_COVERAGE.md) and it abuts
 * main RAM at 0x02000000. The reset path writes a 6-byte 0xFF fill at
 * 0x01FFD364, so the window has to exist; zero-filling it is the same reset
 * contract main RAM gets. */
/* ARM9 DTCM: 16 KiB at 0x027E0000 (GBATEK, "DS Memory Map"). The crt0 stores
 * the interrupt handler pointer at DTCM+0x3FFC (`DTCMData.interruptJumpAddress`,
 * guest_irq.h's DQ_GUEST_IRQ_HANDLER_PTR) and the IRQ stack is derived from the
 * DTCM base, so the window has to be real: without it the handler word read
 * fails and every IRQ would refuse with `no-handler` (CTR-254). */
#define DQ_GAME_DTCM_BASE 0x027E0000u
#define DQ_GAME_DTCM_SIZE 0x00004000u
#define DQ_GAME_ITCM_BASE 0x01FF8000u
#define DQ_GAME_ITCM_SIZE 0x00008000u

/* Prepares the CPU, bus and runtime: zero-fills main RAM, attaches the three
 * main-RAM mirrors, the DS I/O block and palette/OAM, then resets the guest
 * CPU to the ARM reset contract. Idempotent: a second call returns true and keeps the
 * existing state, so a failed setup is retried only by fixing the link, never
 * by re-initializing around it. Returns false only if an internal ABI bind or
 * a bus attach fails (which is a build/link defect, not an input error). */
bool dq_game_runtime_init(void);

/* True after a successful init. Every other entry point rejects calls made
 * before that. */
bool dq_game_runtime_is_ready(void);

/* "ok" after a successful init, otherwise the init step that refused ("bus",
 * "ram-alias", "itcm", "ds-io", "vram", "ipc-mask", "cpu", "bind",
 * "runtime"). The console report carries this name so a run with no `guest`
 * section says which call stopped it instead of leaving it to inference. */
const char *dq_game_runtime_init_reason(void);

/* Guest reset: Supervisor/ARM with IRQ/FIQ disabled, zeroed R0-R15, empty
 * call-return stack, cleared fault/stop state and counters, and the DS I/O
 * register file back at its reset values. Keeps the registered bank and does
 * not touch main RAM, because a guest reset is normally followed by an
 * explicit image load. Returns false before init. */
bool dq_game_runtime_reset(void);

/* Registers the single generated bank for this runtime. Same contract as
 * dq_runtime_register_bank(): one bank, a non-empty count and a non-NULL
 * lookup. Rows with `validation != NULL` are refused by the bank's own lookup
 * callback, not by this module. */
bool dq_game_runtime_register_bank(const dq_generated_bank *bank);
bool dq_game_runtime_unregister_bank(void);

/* Copies `size` bytes into guest main RAM at 0x02000000. Rejects a NULL
 * pointer, a zero size, or a size larger than the 4 MiB window; the window is
 * left unchanged on rejection. Bytes past `size` are not written, so a caller
 * that needs a fully defined window zero-fills via init/reset ordering rather
 * than relying on this call. No hash is computed here. */
bool dq_game_runtime_load_image(const void *bytes, size_t size);

/* Dispatches one guest entry through the registered bank with exchange
 * semantics (CPSR.T comes from PC bit 0). Returns false before init, without a
 * bank, on a dispatch miss, or when the slice stopped. */
bool dq_game_runtime_enter(uint32_t pc);

/* Interpreter fallback for the reset entry, which no generated bank covers:
 * the same contract as dq_runtime_enter_interpreted() on the owned runtime
 * and its own bound interpreter. A generated bank is not required: this is
 * the fallback for a body no bank owns, so a build with no bank still runs
 * the entry (a run with no bank registered must interpret, never return
 * early with no fault). A caller opts in per bounded run; nothing enables
 * it globally. */
bool dq_game_runtime_enter_interpreted(uint32_t pc, uint32_t budget);

/* One fixed step's outcome.
 *
 * `delivered` is true only when the IRQ entry was actually taken; `source` is
 * the IF bit that caused it and `vector` is the handler address the entry
 * actually reached (`cpu->r[15]` after entry), both zero when nothing was
 * delivered.
 *
 * `vector_unbanked` is true when the guest is in IRQ mode at an address no
 * registered bank covers, so the handler cannot run. That is a named state,
 * not a silent no-op: it is exactly what a missing handler looks like, and a
 * caller that wants handler execution must bank that address (or the guest
 * must install a handler this port's image actually contains).
 *
 * `executed` is true when the step ran at least one guest instruction through a
 * registered bank; `insns` is how many retired in this step. `cycles` is the
 * guest time this step advanced the timer/IRQ model by: the cycles the bank's
 * own instructions ticked (`runtime_tick` accounting) when it reported any, and
 * the caller's `guest_cycles` otherwise (a bank built without timing, or a step
 * that executed nothing). It is therefore an accounting quantity, not a device
 * timing claim. */
typedef struct dq_game_runtime_step_info {
    bool delivered;
    uint32_t source;
    uint32_t vector;
    bool executed;
    bool vector_unbanked;
    /* The guest's PC is in neither bank on this step, so nothing ran. Until
     * CTR-271 this was silent: a run that stopped after a few slices looked
     * exactly like one that was still working, with `fault: none` and a PC in
     * the report but no reason for it. */
    bool uncovered;
    uint32_t insns;
    uint32_t cycles;
} dq_game_runtime_step_info;

/* One fixed step, in this order:
 *
 *   1. If a registered bank owns the current PC (mode taken from CPSR.T) and
 *      `guest_cycles` is non-zero, execute one bounded generated slice at that
 *      PC. The slice's instruction budget is `guest_cycles`, i.e. at most one
 *      guest instruction per requested cycle: an upper bound on a step's work,
 *      not a claim about DS timing. The bank's own yield contract
 *      (`runtime_should_yield`) ends the slice earlier.
 *   2. Advance the timer/IRQ model by the cycles the slice actually ticked,
 *      or by `guest_cycles` when the bank ticked none (see
 *      `dq_game_runtime_step_info`).
 *   3. When the request is unmasked and CPSR.I is clear, enter the ARM9 IRQ
 *      exception through `dq_guest_irq_enter`: SPSR_irq = CPSR, IRQ mode,
 *      LR_irq = the interrupted instruction + 4, CPSR.I set and T clear, PC =
 *      the handler word at DTCM+0x3FFC. A refusal (masked IME/IE, no handler,
 *      no IRQ stack) leaves the CPU untouched and is named by
 *      `dq_game_runtime_irq_refusal_reason`. The current bank's SP/LR are
 *      saved by the mode switch.
 *
 * A PC no bank owns executes nothing and records no fault, so a step before the
 * guest reaches banked code is cheap and silent. Interpreter fallback is not
 * used here on purpose: this translation unit must stay free of interpreter
 * symbols (see reset_entry.c); a caller that wants the fallback asks for it
 * explicitly.
 *
 * The entered handler is executable like any other address: when step 3 has
 * taken the entry, the next step runs whatever bank covers that handler — the
 * guest's own ITCM dispatcher, never a hand-written handler. The architectural
 * return (`SUBS PC, LR, #4`, i.e. the bank's `runtime_exception_return(lr - 4)`)
 * restores CPSR from SPSR_irq, swaps the Supervisor bank back and resumes at the
 * interrupted instruction; nothing in this module forces that, it is the
 * instruction doing its job. If no bank covers the handler, the step reports
 * `vector_unbanked` instead of silently idling.
 *
 * The entry does NOT acknowledge the source: hardware clears IF in the handler,
 * so the caller must call `dq_game_runtime_irq_acknowledge` (or run a real
 * handler) before the next step, or the same request is delivered again. The
 * handler body and the exception return are not executed here — there is no
 * guest execution engine in this runtime — so SPSR/LR/mode are left exactly as
 * a handler's prologue would find them.
 *
 * Returns true when the step ran (runtime ready); `*out` may be NULL. */
bool dq_game_runtime_step(uint32_t guest_cycles, dq_game_runtime_step_info *out);

/* EXPERIMENTAL, off by default: scale the guest's stored animation delta
 * (docs/re/OVERLAY_025_ANIMATION.md, Hook A; see dqix3ds/anim_speed.h for what
 * this does and does not establish). `address` is the caller's evidence for its
 * own image (0x020101F4 on the measured USA dump), never a constant here;
 * `factor` is fix4.12 with DQ_ANIM_SPEED_IDENTITY changing nothing. Returns
 * false for a bad factor or a misaligned address; a zero address disables the
 * feature and returns true. The scaled value is written between guest steps,
 * once per distinct value, so it cannot compound. */
bool dq_game_runtime_set_animation_speed(uint32_t address, uint32_t factor);

/* True only while an address is set and the factor is not identity. */
bool dq_game_runtime_animation_speed_active(void);

/* Acknowledges IF bits (write-1-to-clear), the handler's job. Returns false
 * before init. */
bool dq_game_runtime_irq_acknowledge(uint32_t mask);

/* IRQ entries taken since init/reset, for diagnostics and tests. */
uint32_t dq_game_runtime_irq_entries(void);

/* Why the most recent delivery attempt did or did not enter: "entered",
 * "masked-cpsr-i", "masked-ime", "masked-ie", "no-handler", "no-irq-stack"
 * or "invalid-state" (`dq_guest_irq_entry_name`, CTR-254). Entry goes through
 * `dq_guest_irq_enter`, the implementation the host harness shares, and lands
 * on the handler the guest installed at DTCM+0x3FFC rather than on 0x18. */
const char *dq_game_runtime_irq_refusal_reason(void);

/* The owned interpreter, for the executed count and the refusal detail, or
 * NULL before init. */
dq_interp *dq_game_runtime_interp(void);

/* Borrowed views of the owned state, or NULL before init. The bus and runtime
 * are stable for the process lifetime; callers must not replace the storage. */
dq_bus *dq_game_runtime_bus(void);

/* Registers the read-only image windows a later `dq_game_runtime_init` maps: the
 * card at 0x08000000 and the ARM9 BIOS at 0xFFFF0000. Pass NULL to drop the
 * registration (a window already attached to the bus stays attached; the next
 * init rebuilds the bus). The caller owns the windows and must keep them alive
 * while the runtime uses them. Why they matter: the reset path's own DMA reads
 * the ROM header at 0x08000080 and polls for completion (CTR-205), then reads
 * the BIOS at 0xFFFF0020 (CTR-207). */
struct dq_rom_window;
void dq_game_runtime_set_card(struct dq_rom_window *card);
void dq_game_runtime_set_bios9(struct dq_rom_window *bios9);

/* Whether the registered window is on the bus. False covers both "no window
 * registered" and "the bus refused it"; the report carries the same flag and
 * `dq_game_runtime_init_reason()` names the refusal (CTR-248). */
bool dq_game_runtime_card_attached(void);
bool dq_game_runtime_bios9_attached(void);
dq_guest_cpu *dq_game_runtime_cpu(void);
dq_runtime *dq_game_runtime_state(void);

/* The registers that decide whether an IRQ can be delivered, read from the
 * guest's own I/O window and CPSR (CTR-273). A run that retires millions of
 * instructions and takes no interrupt could mean the guest did not enable one,
 * that the CPU masks it, or that nothing is pending; the report prints all
 * three instead of leaving the reader to guess. Values are the guest's, never a
 * host default. */
typedef struct dq_game_runtime_irq_gate {
    uint32_t ime;      /* 0x04000208 bit 0: global enable */
    uint32_t ie;       /* 0x04000210: enabled sources */
    uint32_t iflag;    /* 0x04000214: pending sources */
    uint32_t handler;  /* the pointer IRQ entry reads, 0 when unset */
    uint32_t i_masked; /* 1 when CPSR.I is set */
} dq_game_runtime_irq_gate;

void dq_game_runtime_irq_gate_state(dq_game_runtime_irq_gate *out);

/* A park: a poll loop the model cannot satisfy is not re-executed. After eight
 * identical entry PCs the step only advances time (`parked_steps` counts those
 * steps) and wakes when an enabled request arrives. */
typedef struct dq_game_runtime_park {
    bool parked;
    uint32_t pc;      /* the entry PC the loop keeps returning to */
    uint32_t steps;   /* steps spent parked so far */
    unsigned repeats; /* identical entries seen */
    const char *reason;
} dq_game_runtime_park;

void dq_game_runtime_park_state(dq_game_runtime_park *out);

/* CTR-308: the four measured buckets of the execution cost, so a report can
 * say where the time went instead of only how many instructions ran.
 *  - `insns`        guest instructions a banked slice retired (useful work);
 *  - `parked_steps` steps that only advanced time on a repeated entry PC;
 *  - `wait_steps`   steps that only advanced time on an IntrWait halt;
 *  - `dispatches`   bank entries resolved, the dispatch overhead;
 *  - `reads`/`writes` guest bus accesses, the memory-access overhead. */
typedef struct dq_game_runtime_profile {
    uint32_t insns;
    uint32_t steps;
    uint32_t parked_steps;
    uint32_t wait_steps;
    uint32_t dispatches;
    uint32_t reads;
    uint32_t writes;
    uint32_t faults;
} dq_game_runtime_profile;

void dq_game_runtime_profile_state(dq_game_runtime_profile *out);
void dq_game_runtime_park_reset(void);

/* One VBlank tick at a frame boundary: sets DISPSTAT's status flag and raises
 * IF bit 0 when the guest enabled it there. The frame loop calls this once per
 * presented frame; requests are delivered by the next step, under the same
 * IE/IME/CPSR.I rule as a timer (CTR-276). */
void dq_game_runtime_vblank(void);

/* The DS I/O register file attached to the bus, or NULL before init. For
 * inspection in tests and diagnostics; guest code reaches it through the bus. */
dq_ds_io *dq_game_runtime_io(void);

/* The palette RAM and OAM stores attached to the bus, or NULL before init. */
dq_ds_vram *dq_game_runtime_vram(void);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_GAME_RUNTIME_H */
