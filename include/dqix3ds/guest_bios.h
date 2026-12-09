/* BIOS service calls the guest path reaches, modelled by the runtime.
 *
 * A BIOS SWI is a named service boundary: there is no recompiled BIOS in this
 * port, so a service is modelled when a run needs one, with the semantics its
 * caller relies on and nothing invented around it.
 *
 *   0x0B CpuSet    source, destination, and a control word:
 *                  bits 0-20 count, bit 24 32-bit units, bit 26 fill. Copies
 *                  (or fills) through the guest bus; no other effect.
 *
 * The number-to-service mapping is the documented GBA/NDS numbering that the
 * pinned reference checkout also records
 * (`references/ndsrecomp/docs/bios_analysis.md`: `0x0B CpuSet(t)`) and that
 * GBATEK's "DS BIOS SWI" table lists. The call that reaches it on the reset
 * path is `func_020d12e4`:
 *
 *   push {r3, lr}; ldr r1, =0x0211214C; mov r3, #0; ldr r2, =0x05000001
 *   add r0, sp, #0; str r3, [sp]; blx 0x020001C0 (thunk: swi 0x0B; bx lr)
 *   bl 0x020c7080; strh r0, [r1, #6]
 *
 * 0x05000001 is fill (bit 26), 32-bit (bit 24) and count 1, and the source
 * word is the zero the caller just stored at [sp]: the service writes one zero
 * word to 0x0211214C. Nothing else may be inferred from it.
 *
 *   0x03 WaitByLoop start (R0), end (R1): the BIOS spins until the counter
 *                  reaches the end value. The loop's only effect is elapsed
 *                  time, which this model does not reproduce: the service
 *                  retires immediately and changes no register or memory. The
 *                  reset path calls it once per gamecard retry
 *                  (`src/NitroSDK/Main/func_020d16b0.cpp:126`), so the delay it
 *                  removes is a timing difference, not a state difference.
 *
 *   0x11 LZ77UnCompWram / 0x12 LZ77UnCompVram  source (R0), destination (R1):
 *                  a 4-byte header (type 0x10, then the output size in 24
 *                  bits), then flag bytes whose bits 7..0 say whether the next
 *                  item is a literal byte (0) or a back reference (1). A back
 *                  reference is two bytes: length (bits 7-4) + 3 and a 12-bit
 *                  distance - 1, so the copy reads bytes it already wrote. The
 *                  Wram form writes 8-bit units; the Vram form writes 16-bit
 *                  units at the same byte addresses, which is the same stream
 *                  with a halfword destination. The guest reaches the Wram
 *                  form (`LZ77UnCompReadNormalWrite8bit`, 0x02000140) on the
 *                  path the `eb38a91` run stopped on, so the game's own
 *                  compressed data can be expanded instead of the call
 *                  silently doing nothing.
 *
 * A service that is not modelled returns false, and the caller keeps its
 * boundary-stop behaviour: the run records where it stopped instead of
 * executing a fabricated result.
 */
#ifndef DQIX3DS_GUEST_BIOS_H
#define DQIX3DS_GUEST_BIOS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_BIOS_SWI_CPUSET 0x0Bu
#define DQ_BIOS_SWI_WAITBYLOOP 0x03u
#define DQ_BIOS_SWI_LZ77_WRAM 0x11u
#define DQ_BIOS_SWI_LZ77_VRAM 0x12u
/* The type byte an LZ77 stream starts with; the next three bytes are the
 * decompressed size, little endian (GBATEK "LZ77UnComp"). */
#define DQ_BIOS_LZ77_TYPE 0x10u

/* CpuSet control bits (GBATEK). */
#define DQ_BIOS_CPUSET_COUNT_MASK 0x001FFFFFu
#define DQ_BIOS_CPUSET_32BIT 0x01000000u
#define DQ_BIOS_CPUSET_FILL 0x04000000u

/* Guest memory the service touches. Widths are 2 or 4, addresses are the
 * service's own, and the implementation does not assume a memory map: the
 * caller supplies the bus, so an I/O destination still goes through the
 * device model. */
typedef struct dq_bios_mem {
    void *context;
    uint32_t (*read)(void *context, uint32_t address, unsigned width);
    void (*write)(void *context, uint32_t address, unsigned width,
                  uint32_t value);
} dq_bios_mem;

/* Runs the service `number` against `regs` (r0-r15 as on entry). Returns true
 * when the service is modelled and ran; false otherwise, with no side effect
 * beyond the reads it needed. A handled service leaves the register file to
 * the caller's ABI rule (CpuSet returns nothing). */
bool dq_bios_swi(uint32_t number, uint32_t regs[16], const dq_bios_mem *mem);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_GUEST_BIOS_H */
