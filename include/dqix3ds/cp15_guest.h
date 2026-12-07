/* Guest ARM946E-S CP15 state: the register file the recompiled game talks to.
 *
 * Why this exists (owner directive, correction #2): two different things were
 * being conflated. (a) The *guest* ARM946E-S CP15 register file — what the
 * game reads and writes, with ARM946E-S semantics. (b) The *physical* ARM11
 * configuration of the 3DS — the console's own caches, clock and memory
 * attributes. The port must model (a) exactly and keep (b) behind a separate
 * interface (dqix3ds/host_arm11.h) that guest code can never reach.
 *
 * Encodings, from the ARM946E-S Technical Reference Manual (ARM DDI 0201):
 *   c0,c0,{0,1,2}  main ID / cache type / TCM physical size   (read-only;
 *                  writes are Unpredictable, so this model ignores them)
 *   c1,c0,0        control: [0] PU enable, [2] D-cache, [12] I-cache,
 *                  [16] DTCM enable, [17] DTCM load mode, [18] ITCM enable,
 *                  [19] ITCM load mode, [7] big-endian
 *   c2,c0,{0,1}    data / instruction cache configuration
 *   c3,c0,0        write buffer control
 *   c5,c0,{0..3}   access permission (data, instruction, extended)
 *   c6,c0..c7,{0,1} protection region base+size (0 = data, 1 = instruction).
 *                  NOTE: c6 is the protection unit, *not* the TCM. The DTCM is
 *                  c9,c1,0 (TRM Table 2-1); earlier comments in cp15.h that
 *                  called the c6,c0 access a "DTCM configuration write" were
 *                  wrong and are corrected there.
 *   c7,*           cache maintenance: write-only; reads are Unpredictable, so
 *                  this model returns 0 (the documented no-op behaviour)
 *   c9,c0,{0,1}    cache lockdown, data / instruction
 *   c9,c1,{0,1}    TCM region base+size, data / instruction: [31:12] base,
 *                  [5:1] area size (b0000 = 0KB, b0011 = 4KB, doubling; 0KB
 *                  for b0000..b0010). Reset: base 0, size taken from c0,c0,2.
 *   c13,c0,0       process ID (FCSE)
 *   c15,*          test/debug state
 *
 * The three c0 values are *documented NDS9 model constants*, not measurements
 * of this repository's console: the main ID 0x41059461 is GBATEK's NDS9 value
 * (revision 1, part 0x946, architecture 5 = v5TE, implementer 0x41), the cache
 * type and TCM size are the values the same documentation records (ITCM 32 KB,
 * DTCM 16 KB). Nothing in this file is written by, read from, or otherwise
 * derived from the physical ARM11.
 *
 * Libctru-free and deterministic; host-tested only (tests/test_cp15_guest.c).
 */
#ifndef DQIX3DS_CP15_GUEST_H
#define DQIX3DS_CP15_GUEST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif


#include "dqix3ds/cp15.h"

/* Documented NDS9 constants (GBATEK "ARM CP15 ID Codes" / DeSmuME cp15 init).
 * Model values: not read from the console. */
#define DQ_GUEST_ARM9_MAIN_ID 0x41059461u
#define DQ_GUEST_NDS9_CACHE_TYPE 0x0F0D2112u
#define DQ_GUEST_NDS9_TCM_SIZE 0x00140180u

/* c1 control bits (TRM Table 2-9). */
#define DQ_GUEST_CP15_C1_PU_ENABLE (1u << 0)
#define DQ_GUEST_CP15_C1_DCACHE (1u << 2)
#define DQ_GUEST_CP15_C1_BIG_ENDIAN (1u << 7)
#define DQ_GUEST_CP15_C1_ICACHE (1u << 12)
#define DQ_GUEST_CP15_C1_DTCM_ENABLE (1u << 16)
#define DQ_GUEST_CP15_C1_ITCM_ENABLE (1u << 18)

typedef struct dq_guest_cp15 {
    /* c0: read-only model constants. */
    uint32_t id;
    uint32_t cache_type;
    uint32_t tcm_size;

    /* c1..c13: guest-visible read/write state. Stored exactly as written;
     * the accessors below decode the documented fields. */
    uint32_t control;           /* c1,c0,0 */
    uint32_t cache_config[2];   /* c2,c0,{0,1} data, instruction */
    uint32_t write_buffer;      /* c3,c0,0 */
    uint32_t access_permission[4]; /* c5,c0,0..3 */
    uint32_t protection[8][2];  /* c6,c0..c7,{0,1} base+size */
    uint32_t lockdown[2];       /* c9,c0,{0,1} */
    uint32_t tcm_region[2];     /* c9,c1,{0,1} data, instruction */
    uint32_t process_id;        /* c13,c0,0 */
    uint32_t test_state[3];     /* c15 */

    /* Diagnostics: guest-visible behaviour is unchanged by these. */
    uint32_t cache_ops;      /* c7 writes (cache maintenance issued) */
    uint32_t ignored_writes; /* writes to c0 (Unpredictable on the TRM) */
    uint32_t accesses;       /* every accepted access, read or write */
} dq_guest_cp15;

/* Reset state: c0 constants set, TCM region base 0 with the size taken from
 * the TCM size register (TRM reset behaviour), every read/write register 0
 * (the TRM clears the documented bits at reset). */
void dq_guest_cp15_init(dq_guest_cp15 *cp15);

/* The resolver entry point, matching dq_cp15_access_fn. Installs nothing by
 * itself; `detail` names a refused encoding ("cp15-op1", "cp15-register", …)
 * so a refusal stays visible rather than being guessed. */
dq_cp15_result dq_guest_cp15_access(void *context,
                                    const dq_cp15_access *access,
                                    uint32_t *value, const char **detail);

/* Builds the resolver record for this model (name "arm946e-s-guest"). */
dq_cp15_resolver dq_guest_cp15_make_resolver(dq_guest_cp15 *cp15);

/* Registers the model with dq_cp15_register(). Returns false when another
 * resolver is already installed, leaving it in place. The runtime decides
 * when to install: with none installed the old refusal is unchanged. */
bool dq_guest_cp15_install(dq_guest_cp15 *cp15);
void dq_guest_cp15_uninstall(void);

/* Decoded views of the TCM region registers. `area` is the raw [5:1] field. */
uint32_t dq_guest_cp15_tcm_base(uint32_t region);
uint32_t dq_guest_cp15_tcm_area(uint32_t region);
uint32_t dq_guest_cp15_tcm_bytes(uint32_t region);

bool dq_guest_cp15_dtcm_enabled(const dq_guest_cp15 *cp15);
bool dq_guest_cp15_itcm_enabled(const dq_guest_cp15 *cp15);
bool dq_guest_cp15_big_endian(const dq_guest_cp15 *cp15);

#ifdef __cplusplus
}
#endif
#endif /* DQIX3DS_CP15_GUEST_H */
