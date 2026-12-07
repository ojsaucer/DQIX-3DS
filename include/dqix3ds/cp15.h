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

/* A registered CP15 *write* handler: the configuration writes become a caller
 * input too.
 *
 * Why this exists: with the read resolver installed the reset walk executes 15
 * instructions and then refuses on the configuration write
 * `mcr p15,0,r0,c6,c0,0` at `0x02000AD4` (CTR-126). (Correction, ARM DDI 0201
 * Table 2-1: c6 is the protection-unit region base+size, not the DTCM. The
 * DTCM lives at `c9,c1,0`. The address and encoding above are what the game
 * executed; only the label "DTCM" was wrong. dqix3ds/cp15_guest.h models both
 * correctly.) The write's only effect is
 * device configuration, and this port's memory map is fixed (one 4 MiB window),
 * so a handler records the write and changes nothing; applying a configuration
 * write is OA-019's job, exactly like the values the resolver returns.
 *
 * Contract: `record` receives the decoded write (its `kind` is always
 * `DQ_CP15_WRITE`) and the value written, records it and returns `DQ_CP15_OK`,
 * or `DQ_CP15_REFUSED` and names the reason in `*detail`. It must never touch
 * the bus, the TCM layout or the CPU: only the caller's own record changes,
 * and every value it stores is a caller test configuration, never a 3DS value.
 * It never answers a read. One handler is installed at a time. With no handler
 * (and no resolver, or a resolver that refuses the write) the refusal is
 * exactly today's: `coprocessor`, the same `fault_pc` and nothing executed.
 */
typedef dq_cp15_result (*dq_cp15_write_fn)(void *context,
                                             const dq_cp15_access *access,
                                             uint32_t value,
                                             const char **detail);

typedef struct dq_cp15_writer {
    const char *name; /* named when the write is recorded; never NULL */
    dq_cp15_write_fn record;
    void *context;
} dq_cp15_writer;

/* Installs one write handler. Returns false (and leaves the current one alone)
 * for a NULL/incomplete handler or when one is already installed. A handler and
 * a resolver are independent: either may be installed alone. */
bool dq_cp15_register_writer(const dq_cp15_writer *writer);

/* Removes the installed write handler; with none installed it is a no-op.
 * The resolver, if any, stays installed. */
void dq_cp15_unregister_writer(void);

/* The installed write handler, or NULL. */
const dq_cp15_writer *dq_cp15_writer_get(void);

/* Runs one CP15 access through the installed resolver. A write the resolver
 * refuses (or every write when no resolver is installed) is then offered to the
 * installed write handler; if that also refuses, the result is the resolver's
 * refusal, or `DQ_CP15_REFUSED` with `*detail` "coprocessor" when there was
 * none, so a caller's refusal is exactly today's. `*value` is only written for
 * an accepted read. */
dq_cp15_result dq_cp15_read(const dq_cp15_access *access, uint32_t *value,
                            const char **detail);
dq_cp15_result dq_cp15_write(const dq_cp15_access *access, uint32_t value,
                             const char **detail);

#endif /* DQIX3DS_CP15_H */
