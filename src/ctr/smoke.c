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

#else

bool dq_smoke_run(dq_smoke_result *out) {
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof *out);
    out->state = "not-built";
    return false;
}

#endif
