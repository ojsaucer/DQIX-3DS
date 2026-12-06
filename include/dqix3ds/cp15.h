/* Registered CP15 resolver: the 3DS-specific reads become a caller input.
 *
 * Why this exists: ADR-014 refuses every CP15 access but CRn 7, so the reset
 * path stops at `0x02000AB0` on `mrc p15,0,r0,c1,c0,0` after 6 executed
 * instructions (CTR-122's hardware stop). The register *values* (VINITHI, the
 * endian configuration, the TCM geometry) are OA-019's data, but the *plumbing*
 * does not need them: a caller registers one resolver and both the interpreter
 * and the generated-bank helper ask it. With no resolver installed the refusal
 * is exactly today's, so the rule stands until values are supplied.
 *
 * This module is libctru-free and deterministic. It is NOT a 3DS register
 * model: it stores no register file, no cache state and no timing, and it never
 * invents a value. Every value it returns came from the registered resolver.
 *
 * Contract for a resolver: it receives the decoded access (`kind`, the `Rd` in
 * `reg`, `cp`, `op1`, `crn`, `crm`, `op2`) and returns `DQ_CP15_OK` after
 * setting `*value` (read) or accepting the write value, or `DQ_CP15_REFUSED`
 * and names the reason in `*detail`. It must model CRn 7 as the documented
 * no-op (read yields 0, write changes nothing). One resolver is installed at a
 * time; a second registration is refused until the first is unregistered.
 *
 * Status: host-tested only (tests/test_cp15.c), never a console or game claim.
 */
#ifndef DQIX3DS_CP15_H
#define DQIX3DS_CP15_H

#include <stdbool.h>
#include <stdint.h>

typedef enum dq_cp15_kind {
    DQ_CP15_READ = 0,
    DQ_CP15_WRITE
} dq_cp15_kind;

/* One decoded coprocessor register transfer. The fields are the instruction's
 * own bit fields, so a resolver never has to decode an opcode. */
typedef struct dq_cp15_access {
    dq_cp15_kind kind; /* MRC (read) or MCR (write) */
    unsigned cp;       /* bits 11-8: 15 for CP15 */
    unsigned op1;      /* bits 23-21 */
    unsigned crn;      /* bits 19-16 */
    unsigned crm;      /* bits 3-0 */
    unsigned op2;      /* bits 7-5 */
    unsigned reg;      /* bits 15-12: Rd (read destination, write source) */
} dq_cp15_access;

typedef enum dq_cp15_result {
    DQ_CP15_OK = 0,
    DQ_CP15_REFUSED
} dq_cp15_result;

typedef dq_cp15_result (*dq_cp15_access_fn)(void *context,
                                            const dq_cp15_access *access,
                                            uint32_t *value,
                                            const char **detail);

typedef struct dq_cp15_resolver {
    const char *name; /* named in logs; never NULL when registered */
    dq_cp15_access_fn access;
    void *context;
} dq_cp15_resolver;

/* Stable names: "ok" and "refused". */
const char *dq_cp15_result_name(dq_cp15_result result);

/* The refusal a caller reports with no resolver installed: "coprocessor", the
 * same name the interpreter and the generated-bank helper use today. */
const char *dq_cp15_refused_name(void);

/* Installs one resolver. Returns false (and leaves the current one alone) for
 * a NULL/incomplete resolver or when one is already installed. */
bool dq_cp15_register(const dq_cp15_resolver *resolver);

/* Removes the installed resolver; with none installed it is a no-op. */
void dq_cp15_unregister(void);

/* The installed resolver, or NULL. */
const dq_cp15_resolver *dq_cp15_resolver_get(void);

/* Runs one CP15 access through the installed resolver. Without one (or for
 * another coprocessor number) the result is `DQ_CP15_REFUSED` and `*detail` is
 * "coprocessor", so a caller's refusal is exactly today's. `*value` is only
 * written for an accepted read. */
dq_cp15_result dq_cp15_read(const dq_cp15_access *access, uint32_t *value,
                            const char **detail);
dq_cp15_result dq_cp15_write(const dq_cp15_access *access, uint32_t value,
                             const char **detail);

#endif /* DQIX3DS_CP15_H */
