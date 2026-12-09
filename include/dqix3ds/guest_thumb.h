/* Thumb (ARMv4T) step for the interpreter: the ARM7 firmware's instruction set.
 *
 * Why: `bios7.bin` leaves ARM state at `0x00002DB0`, and `arm7.bin` is Thumb
 * code, so the ARM7 cannot run at all until Thumb works. This is the same
 * contract as the ARM subset: one instruction, exact register/flag/memory
 * effects, and a named refusal for anything not covered (never a skip).
 *
 * Covered groups: move-shifted-register, add/subtract (register and 3-bit
 * immediate), move/compare/add/subtract immediate, ALU operations, hi-register
 * operations and BX, PC-relative load, load/store with register offset and with
 * immediate offset (word, byte, halfword), SP-relative load/store, load address
 * (PC/SP + immediate), add/subtract SP, PUSH/POP, LDMIA/STMIA, conditional
 * branch (B<cond>), unconditional branch, and the two-instruction BL.
 *
 * SWI is a named refusal that carries its number in `detail` ("swi", the number
 * in `fault_addr`): the ARM7 BIOS service table is not implemented here, and a
 * silent return would be a lie.
 */
#ifndef DQIX3DS_GUEST_THUMB_H
#define DQIX3DS_GUEST_THUMB_H

#include "dqix3ds/guest_interp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Executes the Thumb instruction at CPU->R[15]. Returns OK, a named refusal or
 * a bus refusal; the CPU and memory stay untouched on a refusal. */
dq_interp_result dq_thumb_step(dq_interp *it);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_GUEST_THUMB_H */
