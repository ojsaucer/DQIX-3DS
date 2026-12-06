/* The ITCM bank load (M2-162).
 *
 * The game's ARM9 ITCM is not part of the ARM9 program body: the loader's
 * `Itcm` autoload record is {0x01FF8000, 0x1740, 0x5B40}, so it copies
 * 5,952 bytes of code to the ITCM base and zeroes 23,360 bytes of BSS after
 * them (docs/re/CTR050_RESET_CLOSURE.md). The pinned USA extraction writes
 * exactly that slice to `arm9/arm9.bin` file offset 0x0F2E60 - in this tree
 * that is `arm9/itcm.bin` (5,952 B, sha1 d76b5a10...), because the
 * extracted ARM9 body ends where the ITCM copy begins (offset 0x0F2E60 is
 * exactly the 994,912-byte image's end).
 *
 * This module is *not* src/core/reset_entry.c: that file is the reset-entry
 * fallback (`dq_game_runtime_enter_interpreted` / `dq_game_runtime_interp`)
 * and it stays untouched.
 *
 * What this module does and does not do:
 *   * it places a bank the caller supplies, bounded by the ITCM window
 *     (a larger bank, a wrong recorded size or a missing window is a named
 *     refusal and nothing is written),
 *   * it zeroes the BSS that follows the code, because the loader's record
 *     says so (a reused bus must not leak a previous bank's BSS),
 *   * it checks a bank's identity against a recorded SHA-1, so a bank from
 *     another dump is refused by name instead of being executed,
 *   * it never reads the ROM or a file itself. The caller owns the bytes:
 *     the console build reads the owner-supplied ROM's ITCM autoload
 *     record, and the host tools read the pinned extraction. A fabricated
 *     bank is exactly what this contract exists to prevent.
 *
 * The tools still do not feed the bank (M2-163 owns them), so the host walk
 * ends on a fetch at 0x01FFD364 inside the ITCM's zeroed BSS until that
 * wiring lands - a named gap, not hidden here.
 */
#ifndef DQIX3DS_ITCM_BANK_H
#define DQIX3DS_ITCM_BANK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/memory.h"

/* The loader's `Itcm` autoload record: code, then BSS, both inside the
 * 32 KiB ITCM window. */
#define DQ_ITCM_BANK_CODE_SIZE 0x1740u
#define DQ_ITCM_BANK_BSS_SIZE 0x5B40u

/* The identity of the pinned USA ITCM slice (itcm.bin / the ROM's autoload
 * record). Not a security primitive: a provenance fingerprint, like every
 * other SHA-1 in this project. */
#define DQ_ITCM_BANK_SHA1 "d76b5a10d7768f41072b041efecfd205e5df96e2"

typedef enum dq_itcm_bank_status {
    DQ_ITCM_BANK_OK = 0,
    DQ_ITCM_BANK_NO_BUS,
    DQ_ITCM_BANK_NO_BANK,
    DQ_ITCM_BANK_EMPTY,
    DQ_ITCM_BANK_OVERSIZED,
    DQ_ITCM_BANK_WRONG_SIZE,
    DQ_ITCM_BANK_WINDOW_MISSING,
    DQ_ITCM_BANK_IDENTITY_MISMATCH,
    DQ_ITCM_BANK_UNREADABLE
} dq_itcm_bank_status;

const char *dq_itcm_bank_status_name(dq_itcm_bank_status status);

/* True when the bank's SHA-1 equals `expected_hex` (lowercase hex, 40
 * characters). A NULL bank, an empty bank, a NULL or malformed expected
 * string is false, never a match. */
bool dq_itcm_bank_identity(const uint8_t *bank, size_t size,
                           const char *expected_hex);

/* Places the bank at the ITCM base and zeroes its BSS. The caller has
 * already established that these bytes are the game's: this checks the shape
 * (the recorded code size, the window bounds) but not the identity, because
 * a synthetic bank is what the placement test executes. The app calls
 * `dq_itcm_bank_place_verified` below. */
dq_itcm_bank_status dq_itcm_bank_place(dq_bus *bus, const uint8_t *bank,
                                      size_t size);

/* The app's entry point: identity first (DQ_ITCM_BANK_SHA1), then
 * placement, with the same named refusals. Nothing is written on any
 * refusal. */
dq_itcm_bank_status dq_itcm_bank_place_verified(dq_bus *bus,
                                               const uint8_t *bank,
                                               size_t size);

#endif /* DQIX3DS_ITCM_BANK_H */
