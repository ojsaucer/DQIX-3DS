/* Smoke-test entry point for builds that do not link a generated bank.
 *
 * A normal `make` produces this translation unit, so the application always
 * has a `dq_smoke_run` symbol and the report can say so explicitly instead of
 * omitting the test silently. `make SMOKE_BANK=...` compiles
 * src/m2/smoke_bank.c instead and forwards to it.
 */
#include "dqix3ds/smoke.h"

#include <string.h>

#ifdef DQ_SMOKE_BANK

bool dq_smoke_run(dq_smoke_result *out) {
    return dq_smoke_bank_run(out);
}

/* dq_smoke_bank_register is defined next to the bank in src/m2/smoke_bank.c;
 * defining it here too would both duplicate the symbol and recurse. */

#else

bool dq_smoke_run(dq_smoke_result *out) {
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof *out);
    out->state = "not-built";
    return false;
}

/* No bank is linked, so the frame loop executes no guest instructions. The
 * caller prints that rather than letting a zero-instruction run look like a
 * working guest loop. */
bool dq_smoke_bank_register(void) {
    return false;
}

#endif
