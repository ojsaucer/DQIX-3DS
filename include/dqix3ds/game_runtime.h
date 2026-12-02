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
 *     `dq_bus` with no MMIO regions attached;
 *   - one `dq_runtime` bound to `g_cpu` and that bus.
 *
 * Not modeled here: MMIO devices, VRAM, TCM, overlay paging, DMA, cache and
 * access timing, interrupts, instruction decode, or any performance claim.
 * There is no dynamic allocation, no per-frame allocation, no file or ROM
 * access and no libctru dependency. Loading an image is the caller's explicit
 * step; this module never reads a ROM.
 */
#ifndef DQIX3DS_GAME_RUNTIME_H
#define DQIX3DS_GAME_RUNTIME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/generated_runtime.h"
#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

/* DS main RAM window owned by this module. */
#define DQ_GAME_RAM_BASE 0x02000000u
#define DQ_GAME_RAM_SIZE 0x00400000u

/* Prepares the CPU, bus and runtime. Zero-fills main RAM and resets the guest
 * CPU to the ARM reset contract. Idempotent: a second call returns true and
 * keeps the existing state, so a failed setup is retried only by fixing the
 * link, never by re-initializing around it. Returns false only if an internal
 * ABI bind fails (which is a build/link defect, not an input error). */
bool dq_game_runtime_init(void);

/* True after a successful init. Every other entry point rejects calls made
 * before that. */
bool dq_game_runtime_is_ready(void);

/* Guest reset: Supervisor/ARM with IRQ/FIQ disabled, zeroed R0-R15, empty
 * call-return stack, cleared fault/stop state and counters. Keeps the
 * registered bank and does not touch main RAM, because a guest reset is
 * normally followed by an explicit image load. Returns false before init. */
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

/* Borrowed views of the owned state, or NULL before init. The bus and runtime
 * are stable for the process lifetime; callers must not replace the storage. */
dq_bus *dq_game_runtime_bus(void);
dq_guest_cpu *dq_game_runtime_cpu(void);
dq_runtime *dq_game_runtime_state(void);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_GAME_RUNTIME_H */
