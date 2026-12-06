/* Internal bridge hooks shared with the reset-entry fallback.
 *
 * These are not part of the public headers and generated code never calls
 * them: a generated body sees only include/dqix3ds/generated_runtime.h. The
 * bridge owns the fault contract (`record_fault`) and the single active
 * runtime slot; src/core/reset_entry.c reuses both instead of duplicating
 * them, so one fault can never be recorded twice or by two rules.
 */
#ifndef DQIX3DS_RUNTIME_INTERNAL_H
#define DQIX3DS_RUNTIME_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/generated_runtime.h"

/* Records `fault` at `pc` when no fault is set yet and stops the slice:
 * exactly the bridge's own rule, exposed so the fallback entry records the
 * same way. */
void dq_bridge_record_fault(dq_runtime *rt, dq_runtime_fault fault,
                            uint32_t pc);

/* Makes `rt` the runtime the ABI helpers (`dq_runtime_active()`) see. */
void dq_bridge_set_active(dq_runtime *rt);

#endif /* DQIX3DS_RUNTIME_INTERNAL_H */
