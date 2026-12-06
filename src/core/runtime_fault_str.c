/* Stable names for the runtime faults a captured log or report may carry.
 *
 * The research loop works from logs the owner pastes back, so these strings
 * are part of the contract: no spaces, no punctuation, lowercase. A test in
 * tests/test_research_log.c locks every one of them.
 */
#include "dqix3ds/generated_runtime.h"

const char *dq_runtime_fault_str(dq_runtime_fault fault) {
    switch (fault) {
    case DQ_RUNTIME_FAULT_NONE: return "none";
    case DQ_RUNTIME_FAULT_BUS: return "bus";
    case DQ_RUNTIME_FAULT_DISPATCH: return "dispatch";
    case DQ_RUNTIME_FAULT_UNIMPLEMENTED: return "unimplemented";
    case DQ_RUNTIME_FAULT_RETURN_STACK: return "return-stack";
    case DQ_RUNTIME_FAULT_STOP: return "stop";
    }
    return "unknown";
}
