/* ARM9 math coprocessor: divider and square root, 0x04000280..0x040002BF.
 *
 * The register map is not inferred from what a read happened to return. It is
 * GBATEK "DS Maths" and the DS I/O map, corroborated by libnds
 * `nds/arm9/math.h` and by melonDS `NDS.cpp` (`ARM9Read16`/`Write16` cases and
 * `NDS::DivDone`/`NDS::SqrtDone`):
 *
 *   0x04000280  2 bytes  DIVCNT      R/W  bits 0-1 mode, bit 14 DIV0, bit 15 busy
 *   0x04000290  8 bytes  DIV_NUMER   R/W  signed (32-bit in mode 0)
 *   0x04000298  8 bytes  DIV_DENOM   R/W
 *   0x040002A0  8 bytes  DIV_RESULT  R    quotient
 *   0x040002A8  8 bytes  DIVREM_RESULT R  remainder
 *   0x040002B0  2 bytes  SQRTCNT     R/W  bit 0 selects 32/64-bit parameter
 *   0x040002B4  4 bytes  SQRT_RESULT R
 *   0x040002B8  8 bytes  SQRT_PARAM  R/W
 *
 * The divider starts on any write to DIVCNT, DIV_NUMER or DIV_DENOM, and the
 * square root on any write to SQRTCNT or SQRT_PARAM (melonDS does the same).
 * This model always completes immediately, so DIVCNT/SQRTCNT bit 15 reads 0:
 * that is a stated property of the model, not of the hardware's 18/34/13-cycle
 * latency.
 *
 * Why the boot path needs it: `func_020cd594` (0x020CD594..0x020CD5D4) copies
 * the whole block out — `ldr r1,[pc,#52]` -> 0x04000290, `ldm r1,{r2,r3,r4,ip}`
 * (DIV_NUMER and DIV_DENOM), `ldrh ip,[r1,#-16]` (DIVCNT at 0x04000280),
 * `add r1,r1,#40` -> 0x040002B8 then `ldm r1,{r2,r3}` (SQRT_PARAM) and
 * `ldrh r2,[r1,#-8]` (SQRTCNT at 0x040002B0). So the reads are of the written
 * input registers, and a device that answered nothing stopped the boot there.
 */
#ifndef DQIX3DS_NDS_MATH_H
#define DQIX3DS_NDS_MATH_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_NDS_MATH_BASE 0x04000280u
#define DQ_NDS_MATH_SIZE 0x40u

/* Offsets inside the block, for callers that name a register instead of
 * spelling the address. */
enum {
    DQ_NDS_MATH_DIVCNT = 0x00,
    DQ_NDS_MATH_DIV_NUMER = 0x10,
    DQ_NDS_MATH_DIV_DENOM = 0x18,
    DQ_NDS_MATH_DIV_RESULT = 0x20,
    DQ_NDS_MATH_DIVREM_RESULT = 0x28,
    DQ_NDS_MATH_SQRTCNT = 0x30,
    DQ_NDS_MATH_SQRT_RESULT = 0x34,
    DQ_NDS_MATH_SQRT_PARAM = 0x38
};

typedef struct dq_nds_math {
    /* Last written bytes of the R/W registers, in GBATEK's order. DIVCNT's
     * DIV0 bit lives here too; the busy bit is never stored. */
    uint8_t regs[DQ_NDS_MATH_SIZE];
    /* Derived from the written inputs on every write that starts an
     * operation, so a read is always the answer to the latest inputs. */
    uint8_t quotient[8];
    uint8_t remainder[8];
    uint8_t sqrt_result[4];
} dq_nds_math;

void dq_nds_math_reset(dq_nds_math *math);

/* Both return true only inside 0x04000280..0x040002BF; width is 1, 2 or 4. */
bool dq_nds_math_read(const dq_nds_math *math, uint32_t addr, uint32_t width,
                      uint32_t *value);
bool dq_nds_math_write(dq_nds_math *math, uint32_t addr, uint32_t width,
                       uint32_t value);

#ifdef __cplusplus
}
#endif

#endif
